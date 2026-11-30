/*
 *   - 스레드 없이 select 하나로 리슨 소켓과 두 클라이언트를 함께 기다린다.
 *   - 라운드 전환과 재접속 제한 시간은 alarm()과 SIGALRM으로 처리한다.
 *     핸들러는 플래그만 세우고, select가 EINTR로 깨어나면 메인 루프가 처리한다.
 *   - 비트 판정 마감, 체스 한 수 제한, 회복처럼 짧은 시간은
 *     clock_gettime으로 재고 select의 timeout으로 기다린다.
 *   - 끊긴 소켓에 send하면 SIGPIPE로 죽지 않도록 무시하고 EPIPE로 처리한다.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "game.h"
#include "net.h"
#include "protocol.h"

#define DEFAULT_PORT     7000
#define MAX_CONNS        8      /* JOIN 전 연결까지 포함한 최대 연결 수 */
#define SEND_TIMEOUT_MS  2000   /* 이 시간 동안 못 보내면 그 연결을 끊는다 */
#define JOIN_TIMEOUT_MS  3000   /* 접속하고 이 시간 안에 JOIN이 없으면 끊는다 (클라이언트는 바로 보낸다) */
#define NO_PLAYER     (-1)

typedef struct {
    int fd;               /* -1이면 빈 칸 */
    int player;           /* JOIN 전이면 NO_PLAYER */
    int dead;             /* send 실패. 루프 끝에서 정리한다 */
    int64_t opened_ms;    /* accept한 시각. JOIN 시간 제한과 칸이 찼을 때 비울 연결 고르기에 쓴다 */
    NetBuf buf;
} Conn;

typedef struct {
    int joined;
    int ready;            /* 대기실에서 준비를 눌렀다 */
    int conn;             /* 연결된 Conn 번호, 끊겼으면 -1 */
    uint32_t token;       /* 재접속할 때 본인 확인용 */
} PlayerSlot;

typedef struct {
    int listen_fd;
    int one_match;        /* -1: 한 판만 하고 끝낸다 (시험용). 기본은 끝나면 다음 판을 받는다 */
    Conn conns[MAX_CONNS];
    PlayerSlot players[PLAYER_COUNT];
    Game game;
} Server;

static volatile sig_atomic_t g_alarm_fired = 0;
static volatile sig_atomic_t g_quit = 0;

static void on_alarm(int sig)
{
    (void)sig;
    g_alarm_fired = 1;
}

static void on_quit(int sig)
{
    (void)sig;
    g_quit = 1;
}

/* 재접속 토큰. /dev/urandom에서 4바이트를 읽고, 실패하면 시각으로 대신한다. */
static uint32_t make_token(void)
{
    uint32_t token = 0;
    int fd = open("/dev/urandom", O_RDONLY);

    if (fd >= 0) {
        if (read(fd, &token, sizeof(token)) != (ssize_t)sizeof(token))
            token = 0;
        net_close(fd);
    }
    if (token == 0)
        token = (uint32_t)beat_now_ms() ^ (uint32_t)getpid();
    return token ? token : 1;
}

static void send_conn(Server *s, int ci, const Message *msg)
{
    Conn *c = &s->conns[ci];

    if (c->fd < 0 || c->dead)
        return;
    if (net_send(c->fd, msg) < 0)
        c->dead = 1;   /* 콜백 안에서 바로 닫지 않고 루프 끝에서 정리한다 */
}

/* game.c가 부르는 콜백 */
static void game_send(void *ctx, int target, const Message *msg)
{
    Server *s = ctx;
    int p;

    for (p = 0; p < PLAYER_COUNT; p++) {
        if (target != TARGET_ALL && target != p)
            continue;
        if (s->players[p].conn >= 0)
            send_conn(s, s->players[p].conn, msg);
    }
}

static void send_error_conn(Server *s, int ci, uint8_t code)
{
    Message m;
    memset(&m, 0, sizeof(m));
    m.type = MSG_ERROR;
    m.u.error.code = code;
    send_conn(s, ci, &m);
}

/* 대기실 상태를 들어와 있는 사람 모두에게 보낸다 */
static void send_lobby(Server *s)
{
    Message m;
    int p;

    memset(&m, 0, sizeof(m));
    m.type = MSG_LOBBY;
    for (p = 0; p < PLAYER_COUNT; p++) {
        m.u.lobby.joined[p] = (uint8_t)(s->players[p].joined && s->players[p].conn >= 0);
        m.u.lobby.ready[p] = (uint8_t)s->players[p].ready;
    }
    for (p = 0; p < PLAYER_COUNT; p++) {
        if (s->players[p].conn >= 0)
            send_conn(s, s->players[p].conn, &m);
    }
}

static void apply_alarm(Server *s)
{
    if (s->game.alarm_request == ALARM_KEEP)
        return;
    alarm((unsigned)s->game.alarm_request);
    s->game.alarm_request = ALARM_KEEP;
}

static int open_listen_socket(int port)
{
    struct sockaddr_in addr;
    int fd, yes = 1;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }
    /* 서버를 껐다 켜도 같은 포트를 바로 다시 쓸 수 있게 */
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        net_close(fd);
        return -1;
    }
    if (listen(fd, 4) < 0) {
        perror("listen");
        net_close(fd);
        return -1;
    }
    return fd;
}

static void drop_conn(Server *s, int ci);

/* JOIN하지 않은 연결 중 가장 오래된 것의 번호. 없으면 -1 */
static int oldest_unjoined(const Server *s)
{
    int i, best = -1;

    for (i = 0; i < MAX_CONNS; i++) {
        const Conn *c = &s->conns[i];
        if (c->fd >= 0 && c->player == NO_PLAYER &&
            (best < 0 || c->opened_ms < s->conns[best].opened_ms))
            best = i;
    }
    return best;
}

static void accept_conn(Server *s)
{
    int fd, i;

    fd = accept(s->listen_fd, NULL, NULL);
    if (fd < 0) {
        if (errno != EINTR)
            perror("accept");
        return;
    }
    for (i = 0; i < MAX_CONNS; i++) {
        if (s->conns[i].fd < 0)
            break;
    }
    if (i == MAX_CONNS) {
        /*
         * 칸이 다 찼으면 JOIN하지 않은 가장 오래된 연결을 끊고 그 자리를 쓴다.
         * 플레이어는 둘뿐이라 늘 그런 연결이 있으므로, 빈 연결이 재접속을 막지 못한다.
         */
        i = oldest_unjoined(s);
        if (i < 0) {
            net_close(fd);
            return;
        }
        drop_conn(s, i);
    }
    net_tune_socket(fd, SEND_TIMEOUT_MS);
    s->conns[i].fd = fd;
    s->conns[i].player = NO_PLAYER;
    s->conns[i].dead = 0;
    s->conns[i].opened_ms = beat_now_ms();
    net_buf_reset(&s->conns[i].buf);
}

static void drop_conn(Server *s, int ci)
{
    Conn *c = &s->conns[ci];
    int p = c->player;

    if (c->fd < 0)
        return;
    net_close(c->fd);
    c->fd = -1;
    c->player = NO_PLAYER;
    c->dead = 0;

    if (p == NO_PLAYER)
        return;

    s->players[p].conn = -1;

    switch (s->game.phase) {
    case PHASE_WAITING:
        /* 경기 전이면 자리를 비우고 남은 사람에게 대기실을 다시 보낸다 */
        s->players[p].joined = 0;
        s->players[p].ready = 0;
        s->players[p].token = 0;
        send_lobby(s);
        break;
    case PHASE_PLAYING:
    case PHASE_PAUSED:
        game_pause(&s->game, p, beat_now_ms());
        apply_alarm(s);
        break;
    case PHASE_OVER:
        break;
    }
}

static void drop_dead_conns(Server *s)
{
    int i;
    for (i = 0; i < MAX_CONNS; i++) {
        if (s->conns[i].fd >= 0 && s->conns[i].dead)
            drop_conn(s, i);
    }
}

/* JOIN_TIMEOUT_MS가 지나도록 JOIN하지 않은 연결을 끊는다 */
static void drop_idle_conns(Server *s, int64_t now)
{
    int i;
    for (i = 0; i < MAX_CONNS; i++) {
        Conn *c = &s->conns[i];
        if (c->fd >= 0 && c->player == NO_PLAYER && now - c->opened_ms >= JOIN_TIMEOUT_MS)
            drop_conn(s, i);
    }
}

/* 가장 먼저 JOIN 시간 제한이 끝나는 연결까지 남은 ms. 그런 연결이 없으면 -1 */
static int64_t next_idle_deadline(const Server *s, int64_t now)
{
    int i = oldest_unjoined(s);
    int64_t left;

    if (i < 0)
        return -1;
    left = s->conns[i].opened_ms + JOIN_TIMEOUT_MS - now;
    return left > 0 ? left : 0;
}

static void send_welcome(Server *s, int ci, int p, int reconnected)
{
    Message m;
    memset(&m, 0, sizeof(m));
    m.type = MSG_WELCOME;
    m.u.welcome.player = (uint8_t)p;
    m.u.welcome.token = s->players[p].token;
    m.u.welcome.reconnected = (uint8_t)reconnected;
    send_conn(s, ci, &m);
}

static int both_connected(const Server *s)
{
    return s->players[0].conn >= 0 && s->players[1].conn >= 0;
}

/* 대기실: 둘 다 들어와서 준비를 누르면 경기를 시작한다 */
static void handle_ready(Server *s, int p)
{
    if (s->game.phase != PHASE_WAITING) {
        send_error_conn(s, s->players[p].conn, ERR_WRONG_ROUND);
        return;
    }
    if (s->players[p].ready)
        return;
    s->players[p].ready = 1;
    send_lobby(s);
    if (both_connected(s) && s->players[0].ready && s->players[1].ready) {
        game_begin(&s->game, beat_now_ms());
        apply_alarm(s);
    }
}

static void handle_join(Server *s, int ci, uint32_t token)
{
    Conn *c = &s->conns[ci];
    int p;

    if (c->player != NO_PLAYER) {
        send_error_conn(s, ci, ERR_BAD_MESSAGE);
        return;
    }

    if (token == 0) {
        if (s->game.phase != PHASE_WAITING) {
            send_error_conn(s, ci, ERR_FULL);
            c->dead = 1;
            return;
        }
        for (p = 0; p < PLAYER_COUNT; p++) {
            if (!s->players[p].joined)
                break;
        }
        if (p == PLAYER_COUNT) {
            send_error_conn(s, ci, ERR_FULL);
            c->dead = 1;
            return;
        }
        s->players[p].joined = 1;
        s->players[p].conn = ci;
        s->players[p].token = make_token();
        c->player = p;
        send_welcome(s, ci, p, 0);

        send_lobby(s);
        return;
    }

    /* 재접속: 경기 중에 끊긴 자리의 토큰과 맞아야 한다 */
    for (p = 0; p < PLAYER_COUNT; p++) {
        if (s->players[p].joined && s->players[p].conn < 0 &&
            s->players[p].token == token)
            break;
    }
    if (p == PLAYER_COUNT || s->game.phase == PHASE_WAITING ||
        s->game.phase == PHASE_OVER) {
        send_error_conn(s, ci, ERR_BAD_TOKEN);
        c->dead = 1;
        return;
    }

    s->players[p].conn = ci;
    c->player = p;
    send_welcome(s, ci, p, 1);
    {
        static Message state;   /* 체스 기록이 커서 스택 대신 정적 영역에 둔다 */
        memset(&state, 0, sizeof(state));
        state.type = MSG_STATE;
        game_snapshot(&s->game, beat_now_ms(), &state.u.state);
        send_conn(s, ci, &state);
    }
    if (both_connected(s)) {
        game_resume(&s->game, beat_now_ms());
        apply_alarm(s);
    }
}

static void handle_message(Server *s, int ci, const Message *msg)
{
    Conn *c = &s->conns[ci];
    int p = c->player;
    int64_t now = beat_now_ms();
    int err = 0;

    if (msg->type == MSG_JOIN) {
        handle_join(s, ci, msg->u.join.token);
        return;
    }
    if (p == NO_PLAYER) {
        send_error_conn(s, ci, ERR_BAD_MESSAGE);
        return;
    }

    switch (msg->type) {
    case MSG_READY:
        handle_ready(s, p);
        return;
    case MSG_CHESS_MOVE:
        err = game_on_move(&s->game, p, &msg->u.move, now);
        break;
    case MSG_BOX_THROW:
    case MSG_BOX_DEFEND:
    case MSG_BOX_COUNTER:
        err = game_on_box(&s->game, p, msg->type, msg->u.box.beat, msg->u.box.action,
                          msg->u.box.judge, now);
        break;
    default:
        err = ERR_BAD_MESSAGE;   /* 서버가 보내는 종류를 클라이언트가 보냄 */
        break;
    }
    apply_alarm(s);
    if (err)
        send_error_conn(s, ci, (uint8_t)err);
}

static void read_conn(Server *s, int ci)
{
    Conn *c = &s->conns[ci];
    Message msg;
    int r = net_fill(c->fd, &c->buf);

    if (r <= 0) {
        /* 0: 상대가 닫음, -1: 오류(ECONNRESET 등). 둘 다 끊김으로 본다. */
        if (r < 0 && errno != ECONNRESET)
            perror("recv");
        drop_conn(s, ci);
        return;
    }
    while (c->fd >= 0 && !c->dead) {
        r = net_next(&c->buf, &msg);
        if (r == 0)
            break;
        if (r < 0) {
            send_error_conn(s, ci, ERR_BAD_MESSAGE);
            c->dead = 1;
            break;
        }
        handle_message(s, ci, &msg);
    }
}

static void close_all_gracefully(Server *s);

/* 한 판이 끝나면 연결을 정리하고 자리와 경기를 처음 상태로 돌려 다음 판을 받는다 */
static void reset_for_next_match(Server *s)
{
    GameConfig cfg = s->game.cfg;
    int i;

    alarm(0);
    g_alarm_fired = 0;
    close_all_gracefully(s);   /* GAME_OVER를 다 보낸 뒤 닫는다 */
    for (i = 0; i < MAX_CONNS; i++) {
        s->conns[i].fd = -1;
        s->conns[i].player = NO_PLAYER;
        s->conns[i].dead = 0;
    }
    memset(s->players, 0, sizeof(s->players));
    for (i = 0; i < PLAYER_COUNT; i++)
        s->players[i].conn = -1;
    game_init(&s->game, &cfg, game_send, s);
}

static int run(Server *s)
{
    while (!g_quit) {
        fd_set rfds;
        struct timeval tv, *tvp = NULL;
        int64_t wait;
        int maxfd = s->listen_fd, i, n;

        if (s->game.phase == PHASE_OVER) {
            if (s->one_match)
                break;
            reset_for_next_match(s);
            continue;
        }

        if (g_alarm_fired) {
            g_alarm_fired = 0;
            game_on_alarm(&s->game, beat_now_ms());
            apply_alarm(s);
            drop_dead_conns(s);
            continue;
        }

        FD_ZERO(&rfds);
        FD_SET(s->listen_fd, &rfds);
        for (i = 0; i < MAX_CONNS; i++) {
            if (s->conns[i].fd >= 0) {
                FD_SET(s->conns[i].fd, &rfds);
                if (s->conns[i].fd > maxfd)
                    maxfd = s->conns[i].fd;
            }
        }

        {
            int64_t now = beat_now_ms(), idle = next_idle_deadline(s, now);
            wait = game_next_deadline(&s->game, now);
            if (idle >= 0 && (wait < 0 || idle < wait))
                wait = idle;
        }
        if (wait >= 0) {
            tv.tv_sec = (time_t)(wait / 1000);
            tv.tv_usec = (suseconds_t)((wait % 1000) * 1000);
            tvp = &tv;
        }

        n = select(maxfd + 1, &rfds, NULL, NULL, tvp);
        if (n < 0) {
            if (errno == EINTR)
                continue;   /* SIGALRM이나 SIGINT. 위에서 플래그를 본다. */
            perror("select");
            return -1;
        }

        game_tick(&s->game, beat_now_ms());
        apply_alarm(s);

        if (n > 0) {
            if (FD_ISSET(s->listen_fd, &rfds))
                accept_conn(s);
            for (i = 0; i < MAX_CONNS; i++) {
                if (s->conns[i].fd >= 0 && FD_ISSET(s->conns[i].fd, &rfds))
                    read_conn(s, i);
            }
        }
        drop_idle_conns(s, beat_now_ms());
        drop_dead_conns(s);
    }
    return 0;
}

/*
 * 경기가 끝나면 GAME_OVER가 확실히 도착하도록 보내는 쪽만 먼저 닫고(shutdown),
 * 클라이언트가 연결을 닫을 때까지 잠깐 남은 입력을 읽어 버린 뒤 close한다.
 * 읽지 않은 데이터가 남은 채로 close하면 RST가 나가서 마지막 메시지가 사라질 수 있다.
 */
static void close_all_gracefully(Server *s)
{
    int64_t left, until = beat_now_ms() + 1000;   /* 연결이 몇 개든 모두 합쳐 1초까지만 기다린다 */
    struct timeval tv;
    char junk[256];
    int i;

    for (i = 0; i < MAX_CONNS; i++) {
        if (s->conns[i].fd >= 0)
            shutdown(s->conns[i].fd, SHUT_WR);
    }
    for (i = 0; i < MAX_CONNS; i++) {
        if (s->conns[i].fd < 0)
            continue;
        while ((left = until - beat_now_ms()) > 0) {
            tv.tv_sec = left / 1000;
            tv.tv_usec = left % 1000 * 1000;
            setsockopt(s->conns[i].fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            if (recv(s->conns[i].fd, junk, sizeof(junk), 0) <= 0)
                break;
        }
        net_close(s->conns[i].fd);
        s->conns[i].fd = -1;
    }
}

static void usage(const char *prog)
{
    fprintf(stderr, "사용법: %s [-1] [포트]   (예: %s 7000, 기본 포트 %d)\n", prog, prog,
            DEFAULT_PORT);
}

static int set_signal(int sig, void (*handler)(int), const char *name)
{
    if (signal(sig, handler) == SIG_ERR) {
        perror(name);
        return -1;
    }
    return 0;
}

static int parse_positive(const char *s, int *out)
{
    char *end;
    long v = strtol(s, &end, 10);
    if (*s == '\0' || *end != '\0' || v <= 0 || v > 65535)
        return -1;
    *out = (int)v;
    return 0;
}

int main(int argc, char **argv)
{
    static Server server;   /* Game 안의 체스 기록이 커서 정적 영역에 둔다 */
    GameConfig cfg;
    int port = DEFAULT_PORT;
    int opt, i, rc;

    game_config_defaults(&cfg);
    while ((opt = getopt(argc, argv, "c:b:m:r:H:M:1")) != -1) {
        int *target = NULL;
        switch (opt) {
        case 'c': target = &cfg.chess_round_sec; break;
        case 'b': target = &cfg.boxing_round_sec; break;
        case 'm': target = &cfg.move_sec; break;
        case 'r': target = &cfg.reconnect_sec; break;
        case 'H': target = &cfg.start_hp; break;
        case 'M': target = &cfg.start_mp; break;
        case '1': server.one_match = 1; break;
        default:
            usage(argv[0]);
            return 1;
        }
        if (target && parse_positive(optarg, target) < 0) {
            fprintf(stderr, "-%c 값이 잘못됨: %s\n", opt, optarg);
            return 1;
        }
        /* 게이지는 0~100이라, 그보다 큰 시작 값은 복싱 심판이 100으로 잘라 버린다 */
        if ((opt == 'H' || opt == 'M') && *target > BOXING_GAUGE_MAX) {
            fprintf(stderr, "-%c 값은 1~%d: %s\n", opt, BOXING_GAUGE_MAX, optarg);
            return 1;
        }
    }
    /* Proposal의 "./chessboxing-server 7000"처럼 포트만 줘도 된다 */
    if (optind < argc) {
        if (optind + 1 < argc || parse_positive(argv[optind], &port) < 0) {
            usage(argv[0]);
            return 1;
        }
    }
    /* 시그널 핸들러는 플래그만 세운다 */
    if (set_signal(SIGALRM, on_alarm, "signal SIGALRM") < 0 ||
        set_signal(SIGINT, on_quit, "signal SIGINT") < 0 ||
        set_signal(SIGTERM, on_quit, "signal SIGTERM") < 0 ||
        set_signal(SIGPIPE, SIG_IGN, "signal SIGPIPE") < 0)
        return 1;
    srand((unsigned)time(NULL) ^ (unsigned)getpid());   /* 서든데스 선공 */

    for (i = 0; i < MAX_CONNS; i++)
        server.conns[i].fd = -1;
    for (i = 0; i < PLAYER_COUNT; i++)
        server.players[i].conn = -1;
    game_init(&server.game, &cfg, game_send, &server);

    server.listen_fd = open_listen_socket(port);
    if (server.listen_fd < 0)
        return 1;
    printf("포트 %d에서 대기 중\n", port);
    fflush(stdout);

    rc = run(&server);

    alarm(0);
    net_close(server.listen_fd);
    close_all_gracefully(&server);
    return rc < 0 ? 1 : 0;
}
