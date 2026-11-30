/*
 *   ./build/chessboxing                      시작 메뉴 (온라인 대전, 조작법)
 *   ./build/chessboxing <호스트> [포트]       메뉴 없이 바로 접속 (포트 기본 7000)
 *   저장소 루트에서 실행한다 (assets/의 스프라이트와 소리를 읽는다).
 *
 * 클라이언트 메인 루프.
 *   - 키보드(stdin)와 서버 소켓을 select 하나로 기다린다.
 *   - 화면은 render 모듈로 메인 스레드에서만 그리고, 소리는 audio 모듈의 스레드가 낸다.
 *   - 체스판은 서버가 확정한 수 기록(confirmed)을 처음부터 다시 둬서 맞춘다.
 *     내가 둔 수는 바로 화면에 보이고, 서버가 거절하면 기록으로 되돌린다.
 *   - 복싱은 boxing_play가 키를 판정해 BoxingMsg를 만들고, 여기서 패킷으로 바꿔 보낸다.
 *   - 서버와 끊기면 받은 토큰으로 1초마다 다시 접속한다.
 *   - 토큰은 .chessboxing_tokens에도 남겨서, 게임을 껐다 켜도 하던 경기로 돌아간다 (rejoin.c).
 *   - 접속하면 대기실에서 두 사람 모두 준비(Space)를 눌러야 경기가 시작된다.
 */
#include <errno.h>
#include <ncurses.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#include "audio.h"
#include "boxing_play.h"
#include "boxing_view.h"
#include "net_client.h"
#include "rejoin.h"
#include "render/chess_view.h"
#include "render/render.h"

#define ASSET_DIR "assets"

#define DEFAULT_HOST "127.0.0.1"
#define DEFAULT_PORT "7000"

#define FRAME_MS 33
#define RECONNECT_TRY_MS 1000
#define RECONNECT_GIVE_UP_MS 60000   /* 서버의 재접속 제한 시간 기본값과 같게 */
#define REJOIN_WAIT_MS 1000          /* 저장한 토큰으로 들어갈 때 서버 답을 기다리는 시간 */
#define TOAST_MS 1500
#define KO_SHOW_MS 1500              /* 복싱에서 승부가 나면 쓰러지는 장면을 보여 준 뒤 결과 */
#define HOST_LEN 63
#define PORT_LEN 5

#define COLOR_BG 234
#define COLOR_HUD 232
#define COLOR_BAR_BG 238
#define COLOR_HP 167
#define COLOR_MP 68
#define COLOR_TEXT 255
#define COLOR_ACCENT 220
#define COLOR_ALERT 203
#define COLOR_RED_SIDE 203
#define COLOR_BLUE_SIDE 75
#define COLOR_BOX 236
#define COLOR_HELP_KEY 187      /* 도움말: 키 (체스판 크림색) */
#define COLOR_HELP_LABEL 245    /* 도움말: 뜻 */

typedef enum {
    CLIENT_MENU,        /* 시작 메뉴 (아직 접속 전) */
    CLIENT_ADDRESS,     /* 서버 주소 입력 */
    CLIENT_HELP,        /* 조작법 */
    CLIENT_WAITING,     /* 대기실: 접속했고 경기 전 */
    CLIENT_PLAYING,
    CLIENT_PAUSED,
    CLIENT_RECONNECTING,
    CLIENT_OVER
} ClientPhase;

typedef struct {
    NetClient nc;
    const char *host, *port;
    int me;
    ClientPhase phase;

    int round_no, kind, turn;
    int64_t round_end_ms, turn_end_ms;
    int move_sec;
    int hp[PLAYER_COUNT], mp[PLAYER_COUNT];

    Chess chess;
    ChessView view;
    ChessMove confirmed[PROTO_MAX_MOVES];
    int confirmed_len;
    int move_pending;

    int64_t wait_end_ms;
    int64_t next_reconnect_ms;

    const char *over_title, *over_detail;
    int64_t over_show_ms;   /* 이 시각까지는 결과 문구 대신 복싱 KO 장면을 그린다 */
    char toast[32];
    int64_t toast_end_ms;

    BoxingPlay play;

    int from_menu;      /* 메뉴로 시작했으면 경기가 끝난 뒤 메뉴로 돌아간다 */
    int menu_item;
    int address_field;  /* 0 호스트, 1 포트 */
    char host_buf[HOST_LEN + 1], port_buf[PORT_LEN + 1];
    int lobby_joined[PLAYER_COUNT], lobby_ready[PLAYER_COUNT];
    int sent_ready;
    int button;         /* 대기실·결과 화면에서 고른 버튼 (0 왼쪽, 1 오른쪽) */
} Client;

/* 대기실(READY / LEAVE)과 결과 화면(LOBBY / QUIT)의 버튼 두 개 */
#define BUTTON_Y 50
#define BUTTON_H 8
#define BUTTON_W 30
static const int BUTTON_X[2] = { 18, 52 };
#define MENU_Y 30           /* 메뉴 첫 줄 */
#define MENU_GAP 6
#define MENU_X 28           /* 메뉴 줄 상자의 왼쪽 (오른쪽은 대칭) */

static const char *const MENU_TEXT[] = { "ONLINE", "HOW TO PLAY", "QUIT" };
enum { MENU_ONLINE, MENU_HELP, MENU_QUIT, MENU_COUNT };

static volatile sig_atomic_t g_quit;

static void on_quit(int sig)
{
    (void)sig;
    g_quit = 1;
}

static int seconds_left(int64_t end, int64_t now)
{
    return end > now ? (int)((end - now + 999) / 1000) : 0;
}

static void set_toast(Client *c, const char *text, int64_t now)
{
    snprintf(c->toast, sizeof(c->toast), "%s", text);
    c->toast_end_ms = now + TOAST_MS;
}

static void set_over(Client *c, const char *title, const char *detail)
{
    c->phase = CLIENT_OVER;
    c->button = 0;   /* 결과 화면은 LOBBY 버튼부터 */
    c->over_title = title;
    c->over_detail = detail;
    c->view.selected = 0;
}

static void rebuild_board(Client *c)
{
    int i;

    chess_init(&c->chess);
    for (i = 0; i < c->confirmed_len; i++) {
        const ChessMove *m = &c->confirmed[i];
        if (m->from == SQUARE_PASS)
            chess_pass(&c->chess);
        else
            chess_apply(&c->chess, SQUARE_ROW(m->from), SQUARE_COL(m->from),
                        SQUARE_ROW(m->to), SQUARE_COL(m->to));
    }
    c->move_pending = 0;
    c->view.selected = 0;
}

static void confirm_move(Client *c, const ChessMove *m)
{
    if (c->confirmed_len < PROTO_MAX_MOVES)
        c->confirmed[c->confirmed_len++] = *m;
    rebuild_board(c);
}

static int my_turn(const Client *c)
{
    return c->phase == CLIENT_PLAYING && c->kind == ROUND_CHESS &&
           c->turn == c->me && !c->move_pending &&
           c->chess.result == CHESS_ONGOING;
}

/* stderr에 찍힌 글자가 화면을 덮었을 수 있으니 다음 그리기에서 전체를 다시 그린다 (ncurses 시작 전이면 무시) */
static void repaint_after_stderr(void)
{
    if (curscr)
        clearok(curscr, TRUE);
}

static void connection_lost(Client *c, int64_t now)
{
    net_client_close(&c->nc);
    if (c->phase == CLIENT_OVER)
        return;
    if (c->phase == CLIENT_WAITING) {
        /* 경기 전에는 서버가 자리를 비우므로 다시 붙을 경기가 없다 */
        set_over(c, "OFFLINE", "SERVER CLOSED");
        return;
    }
    if (c->nc.token == 0) {
        set_over(c, "OFFLINE", "SERVER CLOSED");
        return;
    }
    if (c->phase == CLIENT_RECONNECTING) {
        /*
         * 다시 붙자마자 또 끊김 (서버가 받아 놓고 닫음). 포기 시각은 처음 끊긴 때 기준으로 두고,
         * 바로 다시 붙지 말고 1초 쉰다.
         */
        c->next_reconnect_ms = now + RECONNECT_TRY_MS;
        return;
    }
    c->phase = CLIENT_RECONNECTING;
    c->wait_end_ms = now + RECONNECT_GIVE_UP_MS;
    c->next_reconnect_ms = now;
    c->view.selected = 0;
    audio_stop_music();
}

/* 프로토콜은 플레이어 0/1(없으면 255), 복싱 규칙은 편 +1 빨강 / -1 파랑 (없으면 0) */
static int side_of(int player)
{
    return player == 0 ? 1 : player == 1 ? -1 : 0;
}

static void to_boxing_msg(const Message *m, BoxingMsg *b)
{
    int p;

    memset(b, 0, sizeof(*b));
    switch (m->type) {
    case MSG_BOX_START:
        b->type = BOXING_MSG_START;
        b->round = m->u.box_start.round_no;
        b->bpm = m->u.box_start.bpm;
        b->start_in_ms = m->u.box_start.start_in_ms;
        b->first_beat = (int)m->u.box_start.first_beat;
        b->end_beat = (int)m->u.box_start.end_beat;
        b->first_attacker = side_of(m->u.box_start.first_attacker);
        b->sudden_death = m->u.box_start.sudden;
        for (p = 0; p < PLAYER_COUNT; p++) {
            b->hp[p] = m->u.box_start.hp[p];
            b->mp[p] = m->u.box_start.mp[p];
        }
        break;
    case MSG_BOX_INCOMING:
        b->type = BOXING_MSG_INCOMING;
        b->side = side_of(m->u.incoming.attacker);
        b->beat = (int)m->u.incoming.beat;
        b->land_beat = (int)m->u.incoming.land_beat;
        b->action = (BoxingAction)m->u.incoming.action;
        b->judge = (BoxingJudge)m->u.incoming.judge;
        break;
    case MSG_BOX_RESULT:
        b->type = BOXING_MSG_RESULT;
        b->side = side_of(m->u.box_result.target);
        b->beat = (int)m->u.box_result.beat;
        b->kind = (BoxingResultKind)m->u.box_result.kind;
        b->damage = m->u.box_result.damage;
        for (p = 0; p < PLAYER_COUNT; p++) {
            b->hp[p] = m->u.box_result.hp[p];
            b->mp[p] = m->u.box_result.mp[p];
        }
        b->winner = side_of(m->u.box_result.winner);
        break;
    default:
        break;
    }
}

static void send_boxing(Client *c, const BoxingMsg *b, int64_t now)
{
    uint8_t type = b->type == BOXING_MSG_THROW ? MSG_BOX_THROW
                 : b->type == BOXING_MSG_DEFEND ? MSG_BOX_DEFEND : MSG_BOX_COUNTER;

    if (net_client_send_box(&c->nc, type, (uint32_t)b->beat, (uint8_t)b->action,
                            (uint8_t)b->judge) < 0)
        connection_lost(c, now);
}

static int in_boxing(const Client *c)
{
    return c->kind == ROUND_BOXING || c->kind == ROUND_SUDDEN;
}

/* 게임 소리 이벤트 → 효과음 파일 */
static void play_sounds(Client *c)
{
    static const AudioSfx SFX[] = {
        AUDIO_SFX_BELL, AUDIO_SFX_READY, AUDIO_SFX_PUNCH, AUDIO_SFX_GUARD, AUDIO_SFX_WHOOSH,
        AUDIO_SFX_PERFECT, AUDIO_SFX_GOOD, AUDIO_SFX_MISS, AUDIO_SFX_COUNTER
    };
    BoxingSound snd;

    while (boxing_play_take_sound(&c->play, &snd))
        if ((unsigned)snd < sizeof(SFX) / sizeof(SFX[0]))
            audio_sfx(SFX[snd]);
}

/*
 * 소리 키: [ ] 소리 지연 보정.
 * 처리했으면 1.
 */
static int audio_key(Client *c, int key, int64_t now)
{
    AudioStatus st;
    char text[32];

    if (key != '[' && key != ']')
        return 0;
    audio_get_status(&st);
    if (!st.ready || st.failed) {
        set_toast(c, st.ready ? "SOUND ERROR" : "NO SOUND", now);
        return 1;
    }
    audio_adjust_offset(key == '[' ? -AUDIO_OFFSET_STEP : AUDIO_OFFSET_STEP);
    audio_get_status(&st);
    snprintf(text, sizeof(text), "SYNC %+dMS", st.offset_ms);
    set_toast(c, text, now);
    return 1;
}

static void select_square(Client *c, int r, int col, int64_t now)
{
    int fr = c->view.selected_r, fc = c->view.selected_c;
    int id = c->chess.piece_id[fr][fc];
    int tr = -1, tc = -1, i, j;
    signed char before[CHESS_SIZE][CHESS_SIZE];

    if (!my_turn(c))
        return;
    memcpy(before, c->chess.board, sizeof(before));
    if (!chess_view_select(&c->view, &c->chess, r, col))
        return;

    /* 손 떨림으로 다른 칸에 둘 수 있어서 기물 번호로 실제 도착 칸을 찾는다 */
    for (i = 0; i < CHESS_SIZE; i++)
        for (j = 0; j < CHESS_SIZE; j++)
            if (c->chess.piece_id[i][j] == id) {
                tr = i;
                tc = j;
            }
    if (tr < 0) {
        rebuild_board(c);
        return;
    }

    c->move_pending = 1;
    if (net_client_send_move(&c->nc, (uint8_t)SQUARE(fr, fc), (uint8_t)SQUARE(tr, tc),
                             (uint8_t)(abs(c->chess.board[tr][tc]) != abs(before[fr][fc])
                                           ? abs(c->chess.board[tr][tc]) : PIECE_NONE),
                             (uint8_t)abs(before[tr][tc])) < 0)
        connection_lost(c, now);
}

static void handle_game_over(Client *c, int winner, int reason)
{
    const char *title = winner == WINNER_DRAW ? "DRAW"
                      : winner == c->me ? "YOU WIN" : "YOU LOSE";
    const char *detail;

    switch (reason) {
    case END_KING:       detail = "KING CAPTURED"; break;
    case END_KO:         detail = "KNOCK OUT"; break;
    case END_MENTAL:     detail = "MENTAL ZERO"; break;
    case END_SUDDEN:     detail = "SUDDEN DEATH"; break;
    case END_DISCONNECT: detail = winner == c->me ? "OPPONENT LEFT" : "TIMED OUT"; break;
    default:             detail = "TIME UP"; break;
    }
    set_over(c, title, detail);
}

static void handle_error(Client *c, int code, int64_t now)
{
    switch (code) {
    case ERR_NOT_YOUR_TURN:
    case ERR_ILLEGAL_MOVE:
        rebuild_board(c);
        set_toast(c, code == ERR_ILLEGAL_MOVE ? "ILLEGAL MOVE" : "NOT YOUR TURN", now);
        break;
    case ERR_FULL:
        set_over(c, "FULL", "SERVER IS FULL");
        break;
    case ERR_BAD_TOKEN:
        /* 서버가 이 토큰의 경기를 이미 끝냈다 */
        rejoin_forget(c->host, c->port, c->nc.token);
        set_over(c, "OFFLINE", "GAME ENDED");
        break;
    default:
        set_toast(c, "ERROR", now);
        break;
    }
}

static void handle_message(Client *c, const Message *m, int64_t now)
{
    int p;

    switch (m->type) {
    case MSG_WELCOME: {
        /*
         * 실행 중에 재접속했으면 판 방향은 그대로이고, 커서도 두던 자리에 남겨 둔다.
         * 게임을 다시 켜서 저장한 토큰으로 들어온 것이면(me가 아직 없음) 처음처럼 맞춘다.
         */
        int first = c->me < 0;
        c->me = m->u.welcome.player;
        if (!m->u.welcome.reconnected || first) {
            chess_view_set_side(&c->view, &c->chess, c->me == 0 ? CHESS_WHITE : CHESS_BLACK);
            boxing_play_init(&c->play, side_of(c->me));
        }
        if (!m->u.welcome.reconnected)
            c->phase = CLIENT_WAITING;
        rejoin_save(c->host, c->port, m->u.welcome.token);
        break;
    }
    case MSG_LOBBY:
        for (p = 0; p < PLAYER_COUNT; p++) {
            c->lobby_joined[p] = m->u.lobby.joined[p];
            c->lobby_ready[p] = m->u.lobby.ready[p];
        }
        break;
    case MSG_ROUND_START:
        c->phase = CLIENT_PLAYING;
        c->round_no = m->u.round.round_no;
        c->kind = m->u.round.kind;
        c->turn = m->u.round.turn;
        c->round_end_ms = m->u.round.seconds ? now + (int64_t)m->u.round.seconds * 1000 : 0;
        c->view.selected = 0;
        if (c->kind == ROUND_CHESS) {
            audio_play_music(MUSIC_CHESS, now);
            audio_sfx(AUDIO_SFX_BELL);
        }
        break;
    case MSG_BOX_START:
    case MSG_BOX_INCOMING:
    case MSG_BOX_RESULT: {
        BoxingMsg b;
        to_boxing_msg(m, &b);
        boxing_play_on_msg(&c->play, &b, now);
        if (m->type == MSG_BOX_START)
            audio_play_music(MUSIC_BOXING, c->play.beat.t0_ms);
        break;
    }
    case MSG_CHESS_RELAY:
        confirm_move(c, &m->u.relay.move);
        break;
    case MSG_CHESS_TURN:
        if (m->u.turn.timeout) {
            ChessMove pass = { SQUARE_PASS, SQUARE_PASS, PIECE_NONE, PIECE_NONE };
            confirm_move(c, &pass);
            if (m->u.turn.turn != c->me)
                set_toast(c, "TIME OUT", now);
        }
        c->turn = m->u.turn.turn;
        c->move_sec = m->u.turn.seconds;
        c->turn_end_ms = now + (int64_t)m->u.turn.seconds * 1000;
        break;
    case MSG_GAUGE:
        for (p = 0; p < PLAYER_COUNT; p++) {
            c->hp[p] = m->u.gauge.hp[p];
            c->mp[p] = m->u.gauge.mp[p];
        }
        if (c->me >= 0)
            c->view.stamina = c->hp[c->me];
        break;
    case MSG_PAUSE:
        audio_stop_music();
        c->phase = CLIENT_PAUSED;
        c->wait_end_ms = now + (int64_t)m->u.pause.wait_seconds * 1000;
        c->view.selected = 0;
        break;
    case MSG_RESUME:
        c->phase = CLIENT_PLAYING;
        break;
    case MSG_STATE: {
        const GameSnapshot *s = &m->u.state;
        c->round_no = s->round_no;
        c->kind = s->kind;
        c->turn = s->turn;
        c->round_end_ms = now + (int64_t)s->remaining * 1000;
        c->turn_end_ms = now + (int64_t)c->move_sec * 1000;
        for (p = 0; p < PLAYER_COUNT; p++) {
            c->hp[p] = s->hp[p];
            c->mp[p] = s->mp[p];
        }
        if (c->me >= 0)
            c->view.stamina = c->hp[c->me];
        c->confirmed_len = s->move_count;
        memcpy(c->confirmed, s->moves, sizeof(ChessMove) * (size_t)c->confirmed_len);
        rebuild_board(c);
        c->phase = s->paused ? CLIENT_PAUSED : CLIENT_PLAYING;
        break;
    }
    case MSG_GAME_OVER:
        handle_game_over(c, m->u.over.winner, m->u.over.reason);
        /* KO·서든데스는 승부를 낸 BOX_RESULT 바로 뒤에 온다. 쓰러지는 장면을 먼저 보여 준다 */
        if (in_boxing(c) && c->play.started && c->play.winner)
            c->over_show_ms = now + KO_SHOW_MS;
        audio_stop_music();
        audio_sfx(AUDIO_SFX_BELL);
        rejoin_forget(c->host, c->port, c->nc.token);
        break;
    case MSG_ERROR:
        handle_error(c, m->u.error.code, now);
        break;
    default:
        break;
    }
}

static void read_server(Client *c, int64_t now)
{
    Message msg;
    int r = net_client_read(&c->nc);
    int k;

    while ((k = net_client_next(&c->nc, &msg)) == 1)
        handle_message(c, &msg, now);
    if (k < 0 || r <= 0)
        connection_lost(c, now);
}

static void try_reconnect(Client *c, int64_t now)
{
    if (c->phase != CLIENT_RECONNECTING || now < c->next_reconnect_ms ||
        net_client_fd(&c->nc) >= 0)
        return;
    if (now >= c->wait_end_ms) {
        set_over(c, "OFFLINE", "SERVER LOST");
        return;
    }
    if (net_client_reconnect(&c->nc, c->host, c->port) < 0) {
        repaint_after_stderr();   /* 실패 메시지가 stderr로 화면 위에 찍힌다 */
        c->next_reconnect_ms = now + RECONNECT_TRY_MS;
    }
}

static int join_server(Client *c);
static void client_reset(Client *c);

static int is_enter(int key)
{
    return key == '\n' || key == '\r' || key == KEY_ENTER;
}

static void menu_key(Client *c, int key)
{
    switch (key) {
    case KEY_UP: case 'w': case 'W':
        c->menu_item = (c->menu_item + MENU_COUNT - 1) % MENU_COUNT;
        break;
    case KEY_DOWN: case 's': case 'S':
        c->menu_item = (c->menu_item + 1) % MENU_COUNT;
        break;
    case ' ': case '\n': case '\r': case KEY_ENTER:
        if (c->menu_item == MENU_ONLINE)
            c->phase = CLIENT_ADDRESS;
        else if (c->menu_item == MENU_HELP)
            c->phase = CLIENT_HELP;
        else
            g_quit = 1;
        break;
    case 'q': case 'Q':
        g_quit = 1;
        break;
    default:
        break;
    }
}

/* 주소 입력: Tab·위아래로 칸 바꾸기, Backspace, Enter 접속, Esc 메뉴 */
static void address_key(Client *c, int key, int64_t now)
{
    char *buf = c->address_field ? c->port_buf : c->host_buf;
    size_t cap = c->address_field ? PORT_LEN : HOST_LEN, len = strlen(buf);

    if (key == 27) {
        c->phase = CLIENT_MENU;
    } else if (key == '\t' || key == KEY_UP || key == KEY_DOWN) {
        c->address_field = !c->address_field;
    } else if (key == KEY_BACKSPACE || key == 127 || key == 8) {
        if (len > 0)
            buf[len - 1] = '\0';
    } else if (is_enter(key)) {
        if (c->host_buf[0] == '\0' || c->port_buf[0] == '\0') {
            set_toast(c, "ENTER ADDRESS", now);
            return;
        }
        c->host = c->host_buf;
        c->port = c->port_buf;
        if (join_server(c) < 0) {
            repaint_after_stderr();   /* 접속 실패 메시지가 stderr로 찍힌다 */
            net_client_init(&c->nc);
            set_toast(c, "CONNECT FAILED", now);
            return;
        }
        if (c->phase == CLIENT_ADDRESS)
            c->phase = CLIENT_WAITING;
    } else if (len < cap && key > 0 && key < 128) {
        int ok = c->address_field ? (key >= '0' && key <= '9')
                                  : ((key >= '0' && key <= '9') || (key >= 'a' && key <= 'z') ||
                                     (key >= 'A' && key <= 'Z') || key == '.' || key == '-' || key == ':');
        if (ok) {
            buf[len] = (char)key;
            buf[len + 1] = '\0';
        }
    }
}

/*
 * 대기실: 0 READY(준비), 1 LEAVE(나가기). 결과 화면: 0 LOBBY(메뉴로), 1 QUIT(끝내기).
 * 메뉴 없이 바로 접속했어도 LOBBY는 메뉴로 간다 (주소는 그대로 남는다).
 */
static void press_button(Client *c, int button, int64_t now)
{
    if (c->phase == CLIENT_WAITING && button == 0) {
        if (!c->sent_ready && c->me >= 0) {
            if (net_client_send_ready(&c->nc) < 0)
                connection_lost(c, now);
            else
                c->sent_ready = 1;
        }
    } else if (c->phase == CLIENT_WAITING || button == 0) {
        if (c->phase == CLIENT_OVER || c->from_menu)
            client_reset(c);
        else
            g_quit = 1;
    } else {
        g_quit = 1;
    }
}

static int button_at(int x, int y)
{
    int i;

    if (y < BUTTON_Y || y >= BUTTON_Y + BUTTON_H)
        return -1;
    for (i = 0; i < 2; i++)
        if (x >= BUTTON_X[i] && x < BUTTON_X[i] + BUTTON_W)
            return i;
    return -1;
}

static int menu_item_at(int x, int y)
{
    int i;

    if (x < MENU_X || x >= RENDER_W - MENU_X)
        return -1;
    for (i = 0; i < MENU_COUNT; i++)
        if (y >= MENU_Y + i * MENU_GAP - 1 && y < MENU_Y + i * MENU_GAP + MENU_GAP)
            return i;
    return -1;
}

static void handle_key(Client *c, int key, int64_t now)
{
    if (c->phase == CLIENT_MENU) {
        menu_key(c, key);
        return;
    }
    if (c->phase == CLIENT_ADDRESS) {   /* 숫자·글자를 입력하므로 소리 키보다 먼저 */
        address_key(c, key, now);
        return;
    }
    if (c->phase == CLIENT_HELP) {
        c->phase = CLIENT_MENU;
        return;
    }
    if (audio_key(c, key, now))
        return;
    if (c->phase == CLIENT_OVER || c->phase == CLIENT_WAITING) {
        if (c->phase == CLIENT_OVER && now < c->over_show_ms)
            return;   /* KO 장면 동안은 버튼이 없다 */
        if (key == KEY_LEFT || key == KEY_UP || key == 'a' || key == 'A' || key == 'w' || key == 'W')
            c->button = 0;
        else if (key == KEY_RIGHT || key == KEY_DOWN || key == 'd' || key == 'D' || key == 's' || key == 'S')
            c->button = 1;
        else if (key == ' ' || is_enter(key))
            press_button(c, c->button, now);
        else if (key == 27 && c->phase == CLIENT_WAITING)
            press_button(c, 1, now);   /* Esc = LEAVE */
        else if ((key == 'q' || key == 'Q') && c->phase == CLIENT_OVER)
            g_quit = 1;
        return;
    }
    if (c->phase != CLIENT_PLAYING)
        return;
    if (in_boxing(c)) {
        /* 판정은 키를 읽은 직후 시각으로 한다 */
        BoxingMsg out;
        if (boxing_play_key(&c->play, key, beat_now_ms(), &out))
            send_boxing(c, &out, now);
        play_sounds(c);
        return;
    }

    switch (key) {
    case KEY_UP: case 'w': case 'W': chess_view_move_cursor(&c->view, -1, 0); break;
    case KEY_DOWN: case 's': case 'S': chess_view_move_cursor(&c->view, 1, 0); break;
    case KEY_LEFT: case 'a': case 'A': chess_view_move_cursor(&c->view, 0, -1); break;
    case KEY_RIGHT: case 'd': case 'D': chess_view_move_cursor(&c->view, 0, 1); break;
    case ' ': case '\n': case KEY_ENTER:
        select_square(c, c->view.cursor_r, c->view.cursor_c, now);
        break;
    case 27:
        c->view.selected = 0;
        break;
    default:
        break;
    }
}

/* 메뉴·대기실·결과 화면의 마우스: 올리면 그 버튼이 노랗게, 누르면 실행 */
static int pointer_event(Client *c, const RenderEvent *ev, int64_t now)
{
    int click = ev->type == RENDER_EVENT_MOUSE, i;

    switch (c->phase) {
    case CLIENT_MENU:
        i = menu_item_at(ev->x, ev->y);
        if (i < 0)
            return 1;
        c->menu_item = i;
        if (click)
            menu_key(c, '\n');
        return 1;
    case CLIENT_HELP:
        if (click)
            c->phase = CLIENT_MENU;
        return 1;
    case CLIENT_WAITING:
    case CLIENT_OVER:
        if (c->phase == CLIENT_OVER && now < c->over_show_ms)
            return 1;
        i = button_at(ev->x, ev->y);
        if (i >= 0) {
            c->button = i;
            if (click)
                press_button(c, i, now);
        }
        return 1;
    default:
        return 0;
    }
}

static void handle_event(Client *c, const RenderEvent *ev, int64_t now)
{
    int r, col;

    if (ev->type == RENDER_EVENT_KEY) {
        handle_key(c, ev->key, now);
    } else if ((ev->type == RENDER_EVENT_MOUSE || ev->type == RENDER_EVENT_HOVER) &&
               pointer_event(c, ev, now)) {
        return;
    } else if (ev->type == RENDER_EVENT_MOUSE && c->phase == CLIENT_PLAYING &&
               c->kind == ROUND_CHESS &&
               chess_view_pick(&c->view, ev->x, ev->y, &r, &col)) {
        select_square(c, r, col, now);
    }
}

static void draw_bar(int x, int y, int w, int value, RenderColor color, int from_right)
{
    int n = w * (value > 100 ? 100 : value) / 100;

    render_rect(x, y, w, 2, COLOR_BAR_BG);
    render_rect(from_right ? x + w - n : x, y, n, 2, color);
}

static void draw_centered(const char *s, int cx, int y, RenderColor color, int scale)
{
    render_text(s, cx - render_text_width(s, scale) / 2, y, color, scale);
}

static void draw_banner(const char *title, const char *line1, const char *line2)
{
    render_rect(10, 16, RENDER_W - 20, 32, COLOR_HUD);
    render_frame(10, 16, RENDER_W - 20, 32, COLOR_ACCENT);
    draw_centered(title, RENDER_W / 2, 20, COLOR_ACCENT, 2);
    if (line1)
        draw_centered(line1, RENDER_W / 2, 34, COLOR_TEXT, 1);
    if (line2)
        draw_centered(line2, RENDER_W / 2, 41, COLOR_TEXT, 1);
}

static void draw_chess_side(const Client *c, int64_t now)
{
    int left = seconds_left(c->turn_end_ms, now);
    int mine = c->turn == c->me;
    char buf[16];

    render_text("MOVE", 6, 25, COLOR_TEXT, 1);
    snprintf(buf, sizeof(buf), "%02d", left);
    render_text(buf, 7, 31, left < 5 ? COLOR_ALERT : COLOR_TEXT, 2);
    render_rect(6, 43, 16, 2, COLOR_BAR_BG);
    if (c->move_sec > 0)
        render_rect(6, 43, 16 * (left > c->move_sec ? c->move_sec : left) / c->move_sec, 2,
                    left < 5 ? COLOR_ALERT : COLOR_ACCENT);

    if (mine)
        render_text("YOUR", 79, 12, COLOR_ACCENT, 1);
    else
        render_text(c->turn == 0 ? "RED" : "BLUE", 79, 12,
                    c->turn == 0 ? COLOR_RED_SIDE : COLOR_BLUE_SIDE, 1);
    render_text("TURN", 79, 19, COLOR_ACCENT, 1);

    chess_view_draw(&c->chess, &c->view);
}

/* 고른 버튼은 노란 테두리와 글자. disabled면 회색 */
static void draw_button(int i, const char *label, int selected, int disabled)
{
    RenderColor frame = disabled ? COLOR_BAR_BG : selected ? COLOR_ACCENT : COLOR_TEXT;

    render_rect(BUTTON_X[i], BUTTON_Y, BUTTON_W, BUTTON_H, COLOR_HUD);
    render_frame(BUTTON_X[i], BUTTON_Y, BUTTON_W, BUTTON_H, frame);
    draw_centered(label, BUTTON_X[i] + BUTTON_W / 2, BUTTON_Y + 2,
                  disabled ? COLOR_BAR_BG : selected ? COLOR_ACCENT : COLOR_TEXT, 1);
}

static void draw_menu(const Client *c)
{
    int i;

    render_clear(COLOR_BG);
    draw_centered("CHESS", RENDER_W / 2, 4, COLOR_RED_SIDE, 2);
    draw_centered("BOXING", RENDER_W / 2, 16, COLOR_BLUE_SIDE, 2);
    for (i = 0; i < MENU_COUNT; i++) {
        int y = MENU_Y + i * MENU_GAP, sel = i == c->menu_item;
        if (sel)
            render_rect(MENU_X, y - 1, RENDER_W - 2 * MENU_X, 7, COLOR_BOX);
        draw_centered(MENU_TEXT[i], RENDER_W / 2, y, sel ? COLOR_ACCENT : COLOR_TEXT, 1);
    }
    draw_centered("W S MOVE  ENTER SELECT", RENDER_W / 2, 54, COLOR_BAR_BG, 1);
}

static void draw_field(const char *label, const char *value, int y, int focused)
{
    int w = RENDER_W - 20;

    render_text(label, 10, y, COLOR_TEXT, 1);
    render_rect(10, y + 7, w, 9, COLOR_BOX);
    render_frame(10, y + 7, w, 9, focused ? COLOR_ACCENT : COLOR_BAR_BG);
    render_text(value, 12, y + 9, COLOR_TEXT, 1);
}

static void draw_address(const Client *c)
{
    render_clear(COLOR_BG);
    draw_centered("ONLINE", RENDER_W / 2, 4, COLOR_ACCENT, 2);
    draw_field("SERVER IP", c->host_buf, 18, c->address_field == 0);
    draw_field("PORT", c->port_buf, 36, c->address_field == 1);
    draw_centered("TAB  ENTER OK  ESC BACK", RENDER_W / 2, 54, COLOR_BAR_BG, 1);
}

/* 도움말 한 줄: 누를 키는 크림색, 뜻은 회색. 키 칸 폭을 맞춰 두 줄이 세로로 정렬된다 */
static void draw_help_row(int x, int key_w, int y, const char *key, const char *label)
{
    render_text(key, x, y, COLOR_HELP_KEY, 1);
    render_text(label, x + key_w, y, COLOR_HELP_LABEL, 1);
}

static void draw_help(void)
{
    static const struct { const char *key, *label; } CHESS[] = {
        { "WASD", "MOVE" }, { "SPACE", "PICK" }, { "MOUSE", "CLICK" }, { "ESC", "CANCEL" },
    }, BOXING[] = {
        { "Q E", "JAB" }, { "A D", "DODGE" }, { "S", "GUARD" }, { "W", "COUNTER" },
    };
    const int left = 3, right = 52, left_w = 22, right_w = 14;   /* 열 시작과 키 칸 폭 */
    size_t i;

    render_clear(COLOR_BG);
    render_rect(0, 0, RENDER_W, 9, COLOR_HUD);
    render_text("HOW TO PLAY", left, 2, COLOR_ACCENT, 1);
    render_text("ANY KEY", RENDER_W - 3 - render_text_width("ANY KEY", 1), 2, COLOR_HELP_LABEL, 1);

    render_text("CHESS", left, 12, COLOR_ACCENT, 1);
    render_text("BOXING", right, 12, COLOR_ACCENT, 1);
    for (i = 0; i < 4; i++) {
        draw_help_row(left, left_w, 19 + (int)i * 6, CHESS[i].key, CHESS[i].label);
        draw_help_row(right, right_w, 19 + (int)i * 6, BOXING[i].key, BOXING[i].label);
    }
}

/* 대기실: 두 자리의 상태와 준비 */
static void draw_lobby(const Client *c)
{
    int p;

    draw_centered("LOBBY", RENDER_W / 2, 11, COLOR_ACCENT, 2);
    for (p = 0; p < PLAYER_COUNT; p++) {
        int x = p == 0 ? 8 : 54, color = p == 0 ? COLOR_RED_SIDE : COLOR_BLUE_SIDE;
        const char *state = !c->lobby_joined[p] ? "EMPTY" : c->lobby_ready[p] ? "READY" : "JOINED";
        render_rect(x, 23, 38, 25, COLOR_BOX);
        render_frame(x, 23, 38, 25, c->lobby_ready[p] ? COLOR_ACCENT : color);
        draw_centered(p == 0 ? "RED" : "BLUE", x + 19, 26, color, 1);
        draw_centered(p == c->me ? "YOU" : "", x + 19, 33, COLOR_TEXT, 1);
        draw_centered(state, x + 19, 40, c->lobby_ready[p] ? COLOR_ACCENT : COLOR_TEXT, 1);
    }
    draw_button(0, c->sent_ready ? "WAITING" : "READY", c->button == 0, c->sent_ready);
    draw_button(1, "LEAVE", c->button == 1, 0);
}

static void draw(Client *c, int64_t now)
{
    int me = c->me < 0 ? 0 : c->me, opp = 1 - me;
    int left = seconds_left(c->round_end_ms, now);
    int ko_scene = c->phase == CLIENT_OVER && now < c->over_show_ms;
    int boxing_drawn = 0;
    char buf[16];

    if (c->phase == CLIENT_MENU || c->phase == CLIENT_ADDRESS || c->phase == CLIENT_HELP) {
        if (c->phase == CLIENT_MENU)
            draw_menu(c);
        else if (c->phase == CLIENT_ADDRESS)
            draw_address(c);
        else
            draw_help();
        if (now < c->toast_end_ms) {
            int w = render_text_width(c->toast, 1);
            render_rect(RENDER_W / 2 - w / 2 - 3, 0, w + 6, 9, COLOR_HUD);
            render_frame(RENDER_W / 2 - w / 2 - 3, 0, w + 6, 9, COLOR_ALERT);
            draw_centered(c->toast, RENDER_W / 2, 2, COLOR_ALERT, 1);
        }
        return;
    }

    /* 복싱 화면은 게이지와 라운드 번호까지 자기가 그린다. KO 장면이 끝나면 결과 문구로 바꾼다 */
    if (in_boxing(c) && c->play.started && (c->phase != CLIENT_OVER || ko_scene)) {
        BoxingScene scene;
        boxing_play_scene(&c->play, now, &scene);
        if (!scene.notice && now < c->toast_end_ms)
            scene.notice = c->toast;
        boxing_view_draw(&scene);
        boxing_drawn = 1;
    }

    if (!boxing_drawn)
        render_clear(COLOR_BG);
    if (!boxing_drawn && c->phase != CLIENT_WAITING) {
        render_rect(0, 0, RENDER_W, 8, COLOR_HUD);
        draw_bar(2, 1, 39, c->hp[me], COLOR_HP, 0);
        draw_bar(2, 4, 39, c->mp[me], COLOR_MP, 0);
        draw_bar(59, 1, 39, c->hp[opp], COLOR_HP, 1);
        draw_bar(59, 4, 39, c->mp[opp], COLOR_MP, 1);
        if (c->round_no > 0) {   /* 경기 전(WAITING)에는 라운드 번호가 없다 */
            snprintf(buf, sizeof(buf), "R%d", c->round_no);
            draw_centered(buf, RENDER_W / 2, 2, COLOR_ACCENT, 1);
        }
    }

    /* 경기가 끝나면 결과 문구만 보이게 판과 시간은 그리지 않는다 */
    if (!boxing_drawn && c->round_no > 0 && c->phase != CLIENT_OVER) {
        if (c->kind == ROUND_CHESS) {
            render_text("ROUND", 4, 48, COLOR_TEXT, 1);
            snprintf(buf, sizeof(buf), "%d:%02d", left / 60, left % 60);
            render_text(buf, 4, 54, COLOR_TEXT, 1);
            draw_chess_side(c, now);
        }
    }

    /*
     * 알림은 위쪽 HUD 가운데에 잠깐 띄운다 (라운드 번호와 게이지 바 안쪽을 가림).
     * 판 위에 띄우면 막 다시 두려는 내 기물 줄을 가린다.
     */
    if (!boxing_drawn && now < c->toast_end_ms) {
        int w = render_text_width(c->toast, 1);
        render_rect(RENDER_W / 2 - w / 2 - 3, 0, w + 6, 9, COLOR_HUD);
        render_frame(RENDER_W / 2 - w / 2 - 3, 0, w + 6, 9, COLOR_ALERT);
        draw_centered(c->toast, RENDER_W / 2, 2, COLOR_ALERT, 1);
    }

    switch (c->phase) {
    case CLIENT_WAITING:
        draw_lobby(c);
        break;
    case CLIENT_PAUSED:
        snprintf(buf, sizeof(buf), "WAIT %d", seconds_left(c->wait_end_ms, now));
        draw_banner("PAUSED", "OPPONENT LEFT", buf);
        break;
    case CLIENT_RECONNECTING:
        snprintf(buf, sizeof(buf), "RETRY %d", seconds_left(c->wait_end_ms, now));
        draw_banner("RECONNECT", "CONNECTION LOST", buf);
        break;
    case CLIENT_OVER:
        if (!ko_scene) {
            draw_banner(c->over_title, c->over_detail, NULL);
            draw_button(0, "LOBBY", c->button == 0, 0);
            draw_button(1, "QUIT", c->button == 1, 0);
        }
        break;
    default:
        break;
    }
}

static void run(Client *c)
{
    while (!g_quit) {
        fd_set rfds;
        struct timeval tv;
        int fd = net_client_fd(&c->nc);
        int maxfd = STDIN_FILENO;
        int64_t now = beat_now_ms();
        RenderEvent ev;
        int n, k;

        c->view.frame = (unsigned long)(now / FRAME_MS);
        draw(c, now);
        render_present();

        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);
        if (fd >= 0) {
            FD_SET(fd, &rfds);
            if (fd > maxfd)
                maxfd = fd;
        }
        tv.tv_sec = 0;
        tv.tv_usec = FRAME_MS * 1000;
        n = select(maxfd + 1, &rfds, NULL, NULL, &tv);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            perror("select");
            break;
        }

        now = beat_now_ms();
        if (n > 0 && fd >= 0 && FD_ISSET(fd, &rfds))
            read_server(c, now);
        /* ncurses가 키를 내부 버퍼에 남겨 둘 수 있어서 select 결과와 상관없이 비운다 */
        for (k = 0; k < 64 && render_poll(&ev, 0); k++)
            handle_event(c, &ev, now);
        try_reconnect(c, now);

        if (c->phase == CLIENT_PLAYING && in_boxing(c)) {
            /* 판정 범위가 닫힌 펀치에 반응 없음(DEFEND)을 보낸다. 여러 개일 수 있다 */
            BoxingMsg out;
            while (boxing_play_tick(&c->play, now, &out))
                send_boxing(c, &out, now);
        }
        play_sounds(c);
    }
}

static void client_init(Client *c, const char *host, const char *port)
{
    int p;

    memset(c, 0, sizeof(*c));
    snprintf(c->host_buf, sizeof(c->host_buf), "%s", host);
    snprintf(c->port_buf, sizeof(c->port_buf), "%s", port);
    net_client_init(&c->nc);
    c->host = c->host_buf;
    c->port = c->port_buf;
    c->me = -1;
    c->phase = CLIENT_WAITING;
    c->move_sec = 10;
    for (p = 0; p < PLAYER_COUNT; p++)
        c->hp[p] = c->mp[p] = 100;
    chess_init(&c->chess);
    chess_view_init(&c->view);
}

/* 경기가 끝나거나 대기실에서 나가면 메뉴로 돌아간다. 입력했던 주소는 남긴다 */
static void client_reset(Client *c)
{
    char host[HOST_LEN + 1], port[PORT_LEN + 1];

    net_client_close(&c->nc);
    snprintf(host, sizeof(host), "%s", c->host_buf);
    snprintf(port, sizeof(port), "%s", c->port_buf);
    client_init(c, host, port);
    c->from_menu = 1;
    c->phase = CLIENT_MENU;
    audio_play_music(MUSIC_CHESS, beat_now_ms());
}

/*
 * 저장한 토큰 하나로 접속한 뒤 서버의 첫 답을 기다린다.
 * WELCOME이면 그것과 이미 도착한 메시지(STATE 등)를 처리하고 1, 거절(BAD_TOKEN)이면 0,
 * 끊기거나 서버가 답하지 않으면 -1.
 */
static int try_rejoin(Client *c)
{
    int64_t until = beat_now_ms() + REJOIN_WAIT_MS;
    Message m;

    for (;;) {
        fd_set rfds;
        struct timeval tv;
        int64_t left;
        int fd = net_client_fd(&c->nc), r = net_client_next(&c->nc, &m);

        if (r < 0)
            return -1;
        if (r == 1) {
            if (m.type != MSG_WELCOME)
                return m.type == MSG_ERROR && m.u.error.code == ERR_BAD_TOKEN ? 0 : -1;
            handle_message(c, &m, beat_now_ms());
            while (net_client_next(&c->nc, &m) == 1)
                handle_message(c, &m, beat_now_ms());
            return 1;
        }
        left = until - beat_now_ms();
        if (left <= 0 || g_quit)
            return -1;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        tv.tv_sec = (time_t)(left / 1000);
        tv.tv_usec = (suseconds_t)((left % 1000) * 1000);
        r = select(fd + 1, &rfds, NULL, NULL, &tv);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            perror("select");
            return -1;
        }
        if (r > 0 && net_client_read(&c->nc) <= 0)
            return -1;
    }
}

/*
 * 이 서버에 남겨 둔 토큰(전에 꺼진 게임이 받은 것)이 있으면 그것으로 재접속해 본다 (게임을 껐다 켠 경우).
 * 모두 거절되면 새로 참가한다. 성공 0, 서버에 닿지 않으면 -1.
 */
static int join_server(Client *c)
{
    uint32_t tokens[REJOIN_MAX];
    int n = rejoin_load(c->host, c->port, tokens), i;

    for (i = 0; i < n; i++) {
        int r;

        if (net_client_connect(&c->nc, c->host, c->port, tokens[i]) < 0)
            return -1;
        r = try_rejoin(c);
        if (r == 1)
            return 0;
        net_client_close(&c->nc);
        if (r < 0)
            break;   /* 서버가 답하지 않음. 새로 참가해 본다 */
        rejoin_forget(c->host, c->port, tokens[i]);   /* 이미 끝난 경기의 토큰 */
    }
    net_client_init(&c->nc);   /* 거절된 토큰을 재접속에 쓰지 않게 */
    return net_client_connect(&c->nc, c->host, c->port, 0);
}

static int set_signal(int sig, void (*handler)(int), const char *what)
{
    if (signal(sig, handler) == SIG_ERR) {
        perror(what);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    static Client c;   /* 체스 기록이 커서 정적 영역에 둔다 */
    const char *host = argc > 1 ? argv[1] : DEFAULT_HOST;
    const char *port = argc > 2 ? argv[2] : DEFAULT_PORT;
    int menu = argc == 1;

    if (argc > 3 || (argc > 1 && strcmp(argv[1], "-h") == 0)) {
        fprintf(stderr, "사용법: %s                  시작 메뉴\n"
                        "        %s <호스트> [포트]   바로 접속 (포트 기본 %s)\n",
                argv[0], argv[0], DEFAULT_PORT);
        return argc > 3 ? 1 : 0;
    }
    /* ncurses는 이미 핸들러가 있는 시그널은 건드리지 않으므로 render_init 전에 단다 */
    if (set_signal(SIGPIPE, SIG_IGN, "signal SIGPIPE") < 0 ||
        set_signal(SIGINT, on_quit, "signal SIGINT") < 0 ||
        set_signal(SIGTERM, on_quit, "signal SIGTERM") < 0)
        return 1;
    srand((unsigned)time(NULL) ^ (unsigned)getpid());

    client_init(&c, host, port);
    {
        /* 스프라이트·소리는 stderr를 쓸 수 있어서 render_init 전에 읽는다 */
        char err[256];
        if (boxing_view_load(ASSET_DIR "/sprites", err, sizeof(err)) != 0) {
            fprintf(stderr, "%s\n(저장소 루트에서 실행하세요)\n", err);
            return 1;
        }
    }
    /* 소리 장치가 없으면 무음으로 계속. 재접속하자마자 라운드 곡을 틀 수 있게 접속보다 먼저 연다 */
    audio_init(ASSET_DIR);
    if (menu) {
        c.from_menu = 1;
        c.phase = CLIENT_MENU;
        audio_play_music(MUSIC_CHESS, beat_now_ms());
    } else if (join_server(&c) < 0) {
        fprintf(stderr, "서버 %s:%s에 접속하지 못했습니다.\n", host, port);
        audio_shutdown();
        return 1;
    }
    if (render_init() != 0) {
        audio_shutdown();
        net_client_close(&c.nc);
        return 1;
    }

    run(&c);

    /* 서버가 끊김을 바로 알고 자리를 비워 두게 연결부터 닫는다 (소리 정리가 늦어도 다시 켜서 들어올 수 있게) */
    net_client_close(&c.nc);
    render_shutdown();
    audio_shutdown();
    if (c.phase == CLIENT_OVER)
        printf("%s - %s\n", c.over_title, c.over_detail);
    return 0;
}
