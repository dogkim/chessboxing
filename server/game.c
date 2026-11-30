/*
 * 수 검증, 복싱 상성, 게이지는 서버가 기준이다.
 */
#include "game.h"

#include <stdlib.h>
#include <string.h>

/* 일반 체스 점수. 킹은 잡으면 경기가 끝나서 0 */
static const int PIECE_VALUE[PIECE_COUNT] = { 0, 1, 3, 5, 9, 0 };

/* 프로토콜 번호와 복싱 규칙(common/boxing_rules.h)의 번호가 같아야 그대로 넘길 수 있다 */
_Static_assert((int)BOX_JAB_L == BOXING_ACT_JAB_L && (int)BOX_COUNTER == BOXING_ACT_COUNTER &&
               (int)BOX_JAB_R == BOXING_ACT_JAB_R && (int)BOX_DODGE_L == BOXING_ACT_DODGE_L &&
               (int)BOX_GUARD == BOXING_ACT_GUARD && (int)BOX_DODGE_R == BOXING_ACT_DODGE_R,
               "BoxAction must match boxing_rules.h");
_Static_assert((int)JUDGE_MISS == BOXING_MISS && (int)JUDGE_GOOD == BOXING_GOOD &&
               (int)JUDGE_PERFECT == BOXING_PERFECT, "Judge must match boxing_rules.h");
_Static_assert((int)BOX_WHIFF == BOXING_WHIFF && (int)BOX_HIT == BOXING_HIT &&
               (int)BOX_GUARDED == BOXING_GUARDED && (int)BOX_DODGED == BOXING_DODGED &&
               (int)BOX_COUNTERED == BOXING_COUNTERED, "BoxResultKind must match boxing_rules.h");

/* first_beat부터 라운드 끝 박까지 걸리는 초 (시작 대기 포함, 올림) */
static int boxing_seconds(int first_beat)
{
    int beats = BOXING_ROUND_BEATS - first_beat;
    return (BOXING_START_DELAY_MS + beats * (60000 / BOXING_BPM) + 999) / 1000;
}

void game_config_defaults(GameConfig *cfg)
{
    cfg->chess_round_sec = 60;
    cfg->boxing_round_sec = boxing_seconds(0);
    cfg->sudden_round_sec = 0;
    cfg->move_sec = 10;
    cfg->reconnect_sec = 60;
    cfg->start_hp = 100;
    cfg->start_mp = 100;
    cfg->think_free_sec = 3;
    cfg->think_drain = 2;
    cfg->timeout_penalty = 15;
    cfg->capture_mp_per_point = 2;
    cfg->regen_interval_ms = 6000;
    cfg->regen_amount = 1;
}

void game_init(Game *g, const GameConfig *cfg, GameSendFn send, void *ctx)
{
    int p;

    memset(g, 0, sizeof(*g));
    g->cfg = *cfg;
    g->send = send;
    g->send_ctx = ctx;
    g->alarm_request = ALARM_KEEP;
    g->winner = WINNER_DRAW;
    for (p = 0; p < PLAYER_COUNT; p++) {
        g->hp[p] = cfg->start_hp;
        g->mp[p] = cfg->start_mp;
    }
}

static void send_to(Game *g, int target, const Message *msg)
{
    g->send(g->send_ctx, target, msg);
}

static void send_gauge(Game *g)
{
    Message m;
    int p;

    memset(&m, 0, sizeof(m));
    m.type = MSG_GAUGE;
    for (p = 0; p < PLAYER_COUNT; p++) {
        m.u.gauge.hp[p] = (uint8_t)g->hp[p];
        m.u.gauge.mp[p] = (uint8_t)g->mp[p];
    }
    send_to(g, TARGET_ALL, &m);
}

static void send_turn(Game *g, int timeout)
{
    Message m;
    memset(&m, 0, sizeof(m));
    m.type = MSG_CHESS_TURN;
    m.u.turn.turn = (uint8_t)g->turn;
    m.u.turn.timeout = (uint8_t)timeout;
    m.u.turn.seconds = (uint16_t)g->cfg.move_sec;
    send_to(g, TARGET_ALL, &m);
}

/* 게이지 최대는 체스·복싱 모두 BOXING_GAUGE_MAX(100). 시작 값(-H, -M)은 최대가 아니다 */
static void change_gauge(int *gauge, int delta)
{
    *gauge = boxing_clamp_gauge(*gauge + delta);
}

static void game_over(Game *g, int winner, EndReason reason)
{
    Message m;

    if (g->phase == PHASE_OVER)
        return;
    g->phase = PHASE_OVER;
    g->winner = winner;
    g->end_reason = reason;
    g->alarm_request = 0;   /* 남은 타이머 취소 */

    memset(&m, 0, sizeof(m));
    m.type = MSG_GAME_OVER;
    m.u.over.winner = (uint8_t)winner;
    m.u.over.reason = (uint8_t)reason;
    send_to(g, TARGET_ALL, &m);
}

/* 체력을 정신력보다 먼저 본다. 끝났으면 1. */
static int check_end(Game *g)
{
    const int *gauges[2] = { g->hp, g->mp };
    static const EndReason reasons[2] = { END_KO, END_MENTAL };
    int k;

    for (k = 0; k < 2; k++) {
        int out0 = gauges[k][0] <= 0, out1 = gauges[k][1] <= 0;
        if (out0 && out1)
            game_over(g, WINNER_DRAW, END_DRAW);
        else if (out0 || out1)
            game_over(g, out0 ? 1 : 0, reasons[k]);
        else
            continue;
        return 1;
    }
    return 0;
}

static int is_boxing(RoundKind kind)
{
    return kind == ROUND_BOXING || kind == ROUND_SUDDEN;
}

/* 복싱 규칙은 편을 +1(빨강)/-1(파랑)로, 프로토콜은 플레이어 0/1로 적는다 */
static int side_of(int player)
{
    return player == 0 ? 1 : -1;
}

static uint8_t player_byte(int side)
{
    return side == 0 ? NO_PLAYER_BYTE : (uint8_t)(side > 0 ? 0 : 1);
}

/* 심판이 만든 메시지를 두 사람에게 보내고, 게이지를 맞추고, 승부가 났으면 끝낸다 */
static void relay_boxing(Game *g, const BoxingMsg *out, int n)
{
    Message m;
    int i, p, changed = 0;

    for (i = 0; i < n; i++) {
        memset(&m, 0, sizeof(m));
        if (out[i].type == BOXING_MSG_INCOMING) {
            m.type = MSG_BOX_INCOMING;
            m.u.incoming.attacker = player_byte(out[i].side);
            m.u.incoming.beat = (uint32_t)out[i].beat;
            m.u.incoming.land_beat = (uint32_t)out[i].land_beat;
            m.u.incoming.action = (uint8_t)out[i].action;
            m.u.incoming.judge = (uint8_t)out[i].judge;
        } else if (out[i].type == BOXING_MSG_RESULT) {
            m.type = MSG_BOX_RESULT;
            m.u.box_result.target = player_byte(out[i].side);
            m.u.box_result.beat = (uint32_t)out[i].beat;
            m.u.box_result.kind = (uint8_t)out[i].kind;
            m.u.box_result.damage = (uint8_t)out[i].damage;
            for (p = 0; p < PLAYER_COUNT; p++) {
                m.u.box_result.hp[p] = (uint8_t)out[i].hp[p];
                m.u.box_result.mp[p] = (uint8_t)out[i].mp[p];
            }
            m.u.box_result.winner = player_byte(out[i].winner);
        } else {
            continue;
        }
        send_to(g, TARGET_ALL, &m);
    }

    for (p = 0; p < PLAYER_COUNT; p++) {
        changed |= g->hp[p] != g->ref.hp[p] || g->mp[p] != g->ref.mp[p];
        g->hp[p] = g->ref.hp[p];
        g->mp[p] = g->ref.mp[p];
    }
    if (changed)
        send_gauge(g);
    if (g->ref.winner)
        game_over(g, player_byte(g->ref.winner), g->kind == ROUND_SUDDEN ? END_SUDDEN : END_KO);
}

/* 복싱 라운드의 박 시계를 맞추고 BOX_START를 보낸다. 재개면 first_beat가 다음 마디 첫 박이다 */
static void start_boxing(Game *g, int first_beat, int64_t now)
{
    BoxingMsg bm;
    Message m;
    int p;

    boxing_ref_make_start(&bm, g->round_no, g->first_attacker, g->kind == ROUND_SUDDEN,
                          g->hp, g->mp);
    bm.first_beat = first_beat;
    boxing_ref_start(&g->ref, &bm, now);

    memset(&m, 0, sizeof(m));
    m.type = MSG_BOX_START;
    m.u.box_start.round_no = (uint16_t)bm.round;
    m.u.box_start.bpm = (uint16_t)bm.bpm;
    m.u.box_start.start_in_ms = (uint16_t)bm.start_in_ms;
    m.u.box_start.first_beat = (uint32_t)bm.first_beat;
    m.u.box_start.end_beat = (uint32_t)bm.end_beat;
    m.u.box_start.first_attacker = player_byte(bm.first_attacker);
    m.u.box_start.sudden = (uint8_t)bm.sudden_death;
    for (p = 0; p < PLAYER_COUNT; p++) {
        m.u.box_start.hp[p] = (uint8_t)bm.hp[p];
        m.u.box_start.mp[p] = (uint8_t)bm.mp[p];
    }
    send_to(g, TARGET_ALL, &m);
}

/* 새 라운드일 때와 끊겼다가 재개할 때 모두 쓴다. seconds가 0이면 시간 제한 없음 */
static void run_round(Game *g, RoundKind kind, int seconds, int first_beat, int64_t now)
{
    Message m;

    g->kind = kind;
    g->round_end_ms = seconds > 0 ? now + (int64_t)seconds * 1000 : 0;
    g->next_regen_ms = now + g->cfg.regen_interval_ms;
    g->alarm_request = seconds;

    if (kind == ROUND_CHESS) {
        g->turn_start_ms = now;
        g->turn_deadline_ms = now + (int64_t)g->cfg.move_sec * 1000;
    }

    memset(&m, 0, sizeof(m));
    m.type = MSG_ROUND_START;
    m.u.round.round_no = (uint16_t)g->round_no;
    m.u.round.kind = (uint8_t)kind;
    m.u.round.seconds = (uint16_t)seconds;
    m.u.round.turn = (uint8_t)g->turn;
    send_to(g, TARGET_ALL, &m);

    if (kind == ROUND_CHESS)
        send_turn(g, 0);
    else
        start_boxing(g, first_beat, now);
}

static void start_round(Game *g, RoundKind kind, int64_t now)
{
    int seconds = kind == ROUND_CHESS ? g->cfg.chess_round_sec
                : kind == ROUND_BOXING ? g->cfg.boxing_round_sec
                : g->cfg.sudden_round_sec;

    if (kind == ROUND_BOXING)
        g->first_attacker = ++g->boxing_rounds % 2 ? 1 : -1;
    else if (kind == ROUND_SUDDEN)
        g->first_attacker = rand() % 2 ? 1 : -1;
    g->round_no++;
    run_round(g, kind, seconds, 0, now);
}

void game_begin(Game *g, int64_t now)
{
    g->phase = PHASE_PLAYING;
    g->turn = 0;   /* 플레이어 0이 백, 먼저 둔다 */
    chess_init(&g->chess);
    send_gauge(g);
    start_round(g, ROUND_CHESS, now);
}

static int remaining_sec(const Game *g, int64_t now)
{
    int64_t left = g->round_end_ms - now;
    if (g->round_end_ms == 0 || left <= 0)
        return 0;
    return (int)((left + 999) / 1000);
}

void game_on_alarm(Game *g, int64_t now)
{
    if (g->phase == PHASE_PAUSED) {
        /* 재접속 제한 시간이 지났다. 남아 있는 쪽이 이긴다. */
        game_over(g, 1 - g->missing, END_DISCONNECT);
        return;
    }
    if (g->phase != PHASE_PLAYING)
        return;

    switch (g->kind) {
    case ROUND_CHESS:
        start_round(g, ROUND_BOXING, now);
        break;
    case ROUND_BOXING:
        start_round(g, ROUND_CHESS, now);
        break;
    case ROUND_SUDDEN:
        game_over(g, WINNER_DRAW, END_DRAW);
        break;
    default:
        break;
    }
}

static void pass_turn(Game *g, int timeout, int64_t now)
{
    g->turn = 1 - g->turn;
    g->turn_start_ms = now;
    g->turn_deadline_ms = now + (int64_t)g->cfg.move_sec * 1000;
    send_turn(g, timeout);
}

/* 프로토콜의 기물 번호를 엔진 번호와 같게 맞춰 두었다. 어긋나면 컴파일이 멈춘다. */
_Static_assert((int)PIECE_PAWN == CHESS_PAWN && (int)PIECE_KNIGHT == CHESS_KNIGHT &&
               (int)PIECE_ROOK == CHESS_ROOK && (int)PIECE_QUEEN == CHESS_QUEEN &&
               (int)PIECE_KING == CHESS_KING, "PieceType must match chess_rules.h");
_Static_assert(BOARD_SIDE == CHESS_SIZE, "board size must match chess_rules.h");

/* 잡힌 기물과 승진은 클라이언트 값을 믿지 않고 엔진 판으로 다시 계산한다 */
static int engine_apply(Game *g, ChessMove *mv)
{
    int r1 = SQUARE_ROW(mv->from), c1 = SQUARE_COL(mv->from);
    int r2 = SQUARE_ROW(mv->to), c2 = SQUARE_COL(mv->to);
    int moving, target;

    if (mv->from >= BOARD_SQUARES || mv->to >= BOARD_SQUARES)
        return 0;
    if (g->chess.turn != (g->turn == 0 ? CHESS_WHITE : CHESS_BLACK))
        return 0;   /* 서버 차례와 엔진 차례는 항상 같아야 한다 */
    if (!chess_can_move(&g->chess, r1, c1, r2, c2))
        return 0;

    moving = g->chess.board[r1][c1];
    target = g->chess.board[r2][c2];
    mv->captured = (uint8_t)(target < 0 ? -target : target);
    mv->promo = (uint8_t)((moving == CHESS_PAWN || moving == -CHESS_PAWN) &&
                          (r2 == 0 || r2 == BOARD_SIDE - 1) ? PIECE_QUEEN : PIECE_NONE);
    return chess_apply(&g->chess, r1, c1, r2, c2);
}

/* 1이면 경기가 끝났거나 서든데스로 넘어갔다 */
static int engine_check_result(Game *g, int64_t now)
{
    switch (g->chess.result) {
    case CHESS_ONGOING:
        return 0;
    case CHESS_WHITE_WINS:
        game_over(g, 0, END_KING);
        return 1;
    case CHESS_BLACK_WINS:
        game_over(g, 1, END_KING);
        return 1;
    default:   /* 기물 부족, 20수, 3회 반복, 둘 곳 없음 */
        start_round(g, ROUND_SUDDEN, now);
        return 1;
    }
}

int game_on_move(Game *g, int player, const ChessMove *move, int64_t now)
{
    Message m;
    ChessMove mv = *move;
    int opponent = 1 - player;
    int64_t think_sec;

    if (g->phase != PHASE_PLAYING || g->kind != ROUND_CHESS)
        return ERR_WRONG_ROUND;
    if (player != g->turn)
        return ERR_NOT_YOUR_TURN;
    if (!engine_apply(g, &mv))
        return ERR_ILLEGAL_MOVE;

    /* 오래 고민하면 정신력이 준다 */
    think_sec = (now - g->turn_start_ms) / 1000;
    if (think_sec > g->cfg.think_free_sec)
        change_gauge(&g->mp[player],
                     -(int)(think_sec - g->cfg.think_free_sec) * g->cfg.think_drain);

    if (g->move_count < PROTO_MAX_MOVES)
        g->moves[g->move_count++] = mv;

    memset(&m, 0, sizeof(m));
    m.type = MSG_CHESS_RELAY;
    m.u.relay.player = (uint8_t)player;
    m.u.relay.move = mv;
    send_to(g, TARGET_ALL, &m);

    /* 기물을 잃으면 정신력이 준다 */
    if (mv.captured != PIECE_NONE && mv.captured != PIECE_KING)
        change_gauge(&g->mp[opponent],
                     -PIECE_VALUE[mv.captured] * g->cfg.capture_mp_per_point);
    send_gauge(g);

    if (mv.captured == PIECE_KING) {
        game_over(g, player, END_KING);
        return 0;
    }
    if (check_end(g) || engine_check_result(g, now))
        return 0;

    pass_turn(g, 0, now);
    return 0;
}

static void chess_timeout(Game *g, int64_t now)
{
    change_gauge(&g->mp[g->turn], -g->cfg.timeout_penalty);
    send_gauge(g);
    if (check_end(g))
        return;
    chess_pass(&g->chess);
    /* 재접속한 클라이언트가 기록을 다시 둘 때 차례가 어긋나지 않도록 넘김도 남긴다 */
    if (g->move_count < PROTO_MAX_MOVES) {
        ChessMove pass = { SQUARE_PASS, SQUARE_PASS, PIECE_NONE, PIECE_NONE };
        g->moves[g->move_count++] = pass;
    }
    pass_turn(g, 1, now);
    /* 넘긴 뒤 둘 곳이 없거나 20수가 차면 무승부 */
    engine_check_result(g, now);
}

int game_on_box(Game *g, int player, uint8_t type, uint32_t beat, uint8_t action,
                uint8_t judge, int64_t now)
{
    BoxingMsg in, out[BOX_OUT_MAX];

    if (g->phase != PHASE_PLAYING || !is_boxing(g->kind))
        return ERR_WRONG_ROUND;
    if (judge > JUDGE_PERFECT || beat > (uint32_t)BOXING_ROUND_BEATS * 1000)
        return ERR_BAD_MESSAGE;
    if (type == MSG_BOX_THROW && action != BOX_JAB_L && action != BOX_JAB_R)
        return ERR_BAD_MESSAGE;
    if (type == MSG_BOX_DEFEND && action != BOX_NONE && action != BOX_DODGE_L &&
        action != BOX_GUARD && action != BOX_DODGE_R)
        return ERR_BAD_MESSAGE;

    memset(&in, 0, sizeof(in));
    in.type = type == MSG_BOX_THROW ? BOXING_MSG_THROW
            : type == MSG_BOX_DEFEND ? BOXING_MSG_DEFEND : BOXING_MSG_COUNTER;
    in.side = side_of(player);
    in.beat = (int)beat;
    in.action = type == MSG_BOX_COUNTER ? BOXING_ACT_COUNTER : (BoxingAction)action;
    in.judge = (BoxingJudge)judge;
    /* 공격자가 아님, 던질 수 없는 박처럼 규칙에 맞지 않으면 심판이 조용히 버린다 */
    relay_boxing(g, out, boxing_ref_receive(&g->ref, &in, now, out, BOX_OUT_MAX));
    return 0;
}

void game_tick(Game *g, int64_t now)
{
    int p, changed = 0;

    if (g->phase != PHASE_PLAYING)
        return;

    if (g->kind == ROUND_CHESS && now >= g->turn_deadline_ms)
        chess_timeout(g, now);

    if (is_boxing(g->kind)) {
        /* 답이 없는 펀치는 반응 없음으로 판정하고, 마디가 끝나면 정신력을 올린다 */
        BoxingMsg out[BOX_OUT_MAX];
        relay_boxing(g, out, boxing_ref_tick(&g->ref, now, out, BOX_OUT_MAX));
        return;
    }

    if (g->phase != PHASE_PLAYING || g->cfg.regen_interval_ms <= 0)
        return;
    while (now >= g->next_regen_ms) {
        g->next_regen_ms += g->cfg.regen_interval_ms;
        for (p = 0; p < PLAYER_COUNT; p++) {
            /* 체스하는 동안 체력이 돌아온다 */
            int before = g->hp[p];
            change_gauge(&g->hp[p], g->cfg.regen_amount);
            changed |= g->hp[p] != before;
        }
    }
    if (changed)
        send_gauge(g);
}

int64_t game_next_deadline(const Game *g, int64_t now)
{
    int64_t next;

    if (g->phase != PHASE_PLAYING)
        return -1;
    if (is_boxing(g->kind))
        return BOX_TICK_MS;

    next = g->turn_deadline_ms;
    if (g->cfg.regen_interval_ms > 0 && g->next_regen_ms < next)
        next = g->next_regen_ms;
    return next > now ? next - now : 0;
}

void game_pause(Game *g, int missing, int64_t now)
{
    Message m;

    if (g->phase == PHASE_PAUSED) {
        /* 나머지 한 명도 끊겼다. 먼저 끊긴 쪽 기준으로 계속 기다린다. */
        return;
    }
    if (g->phase != PHASE_PLAYING)
        return;

    g->phase = PHASE_PAUSED;
    g->paused_remaining = remaining_sec(g, now);
    if (g->round_end_ms > 0 && g->paused_remaining < 1)
        g->paused_remaining = 1;
    if (is_boxing(g->kind)) {
        /* 날아오던 펀치는 없애고, 재개하면 다음 마디 첫 박부터 다시 한다 */
        int current = beat_floor(&g->ref.beat, now);
        g->resume_beat = current < BOXING_INTRO_BEATS ? 0
                       : BOXING_INTRO_BEATS + (boxing_bar_of(current) + 1) * BOXING_BAR_BEATS;
    }
    g->missing = missing;
    g->alarm_request = g->cfg.reconnect_sec;

    memset(&m, 0, sizeof(m));
    m.type = MSG_PAUSE;
    m.u.pause.missing = (uint8_t)missing;
    m.u.pause.wait_seconds = (uint16_t)g->cfg.reconnect_sec;
    send_to(g, TARGET_ALL, &m);
}

void game_resume(Game *g, int64_t now)
{
    Message m;

    if (g->phase != PHASE_PAUSED)
        return;
    g->phase = PHASE_PLAYING;

    memset(&m, 0, sizeof(m));
    m.type = MSG_RESUME;
    send_to(g, TARGET_ALL, &m);

    /* 같은 라운드를 남은 시간만큼 다시 시작한다. 체스 차례는 시간을 새로 준다. */
    if (g->kind == ROUND_BOXING) {
        int seconds;
        if (g->resume_beat >= BOXING_ROUND_BEATS) {
            start_round(g, ROUND_CHESS, now);   /* 남은 마디가 없다 */
            return;
        }
        /* 시작 대기만큼 늘리되, -b로 줄인 라운드 길이는 넘기지 않는다 */
        seconds = boxing_seconds(g->resume_beat);
        if (seconds > g->paused_remaining + BOXING_START_DELAY_MS / 1000)
            seconds = g->paused_remaining + BOXING_START_DELAY_MS / 1000;
        run_round(g, g->kind, seconds, g->resume_beat, now);
        return;
    }
    run_round(g, g->kind, g->paused_remaining, g->resume_beat, now);
}

void game_snapshot(const Game *g, int64_t now, GameSnapshot *snap)
{
    int p;

    memset(snap, 0, sizeof(*snap));
    snap->round_no = (uint16_t)g->round_no;
    snap->kind = (uint8_t)g->kind;
    snap->remaining = (uint16_t)(g->phase == PHASE_PAUSED
                                 ? g->paused_remaining
                                 : remaining_sec(g, now));
    snap->turn = (uint8_t)g->turn;
    for (p = 0; p < PLAYER_COUNT; p++) {
        snap->hp[p] = (uint8_t)g->hp[p];
        snap->mp[p] = (uint8_t)g->mp[p];
    }
    snap->paused = g->phase == PHASE_PAUSED;
    snap->move_count = (uint16_t)g->move_count;
    memcpy(snap->moves, g->moves, sizeof(ChessMove) * (size_t)g->move_count);
}
