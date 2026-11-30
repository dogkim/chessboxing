/*
 * 소켓이나 시그널은 모른다. server.c가 현재 시각(ms)을 넘겨 주고,
 * 보낼 메시지는 GameSendFn 콜백으로 돌려준다.
 * 라운드 타이머를 다시 맞춰야 하면 alarm_request에 초를 적어 두고,
 * server.c가 그 값으로 alarm()을 부른다.
 */
#ifndef GAME_H
#define GAME_H

#include <stdint.h>

#include "boxing_ref.h"
#include "chess_rules.h"
#include "protocol.h"

#define TARGET_ALL      (-1)
#define ALARM_KEEP      (-1)   /* alarm_request: 바꿀 것 없음 */
#define BOX_TICK_MS     20     /* 복싱 중 심판 시간 초과·마디 회복을 확인하는 주기 */
#define BOX_OUT_MAX     8      /* 메시지 하나에 심판이 내보내는 메시지 최대 개수 */

/*
 * 조정할 수치는 전부 여기 모은다.
 * 복싱 박자·데미지·회복은 common/boxing_rules.h의 값을 쓴다 (음악 BPM과 묶여 있다).
 */
typedef struct {
    int chess_round_sec;
    int boxing_round_sec;     /* 기본값은 시작 대기 3초 + 104박(약 35초) = 38초 */
    int sudden_round_sec;     /* 0이면 제한 없음. 체력이 0이 되면 끝 */
    int move_sec;
    int reconnect_sec;
    int start_hp;             /* 1~BOXING_GAUGE_MAX. 게이지 최대는 언제나 BOXING_GAUGE_MAX(100) */
    int start_mp;
    int think_free_sec;       /* 이 시간까지는 고민해도 정신력이 줄지 않음 */
    int think_drain;          /* 그 뒤 1초마다 줄어드는 정신력 */
    int timeout_penalty;      /* 한 수 시간 초과 시 정신력 감소 */
    int capture_mp_per_point; /* 기물 점수 1점당 잃는 정신력 */
    int regen_interval_ms;
    int regen_amount;         /* 체스 중 체력 회복량. 복싱 중 정신력은 마디마다 심판이 올린다 */
} GameConfig;

typedef enum {
    PHASE_WAITING,   /* 두 명이 모이기 전 */
    PHASE_PLAYING,
    PHASE_PAUSED,    /* 누군가 끊겨서 멈춤 */
    PHASE_OVER
} GamePhase;

typedef void (*GameSendFn)(void *ctx, int target, const Message *msg);

typedef struct {
    GameConfig cfg;
    GameSendFn send;
    void *send_ctx;

    GamePhase phase;
    int alarm_request;        /* server.c가 읽고 ALARM_KEEP으로 되돌린다 */

    int hp[PLAYER_COUNT];
    int mp[PLAYER_COUNT];

    RoundKind kind;
    int round_no;
    int64_t round_end_ms;
    int paused_remaining;     /* 멈췄을 때 라운드에 남아 있던 초 */
    int missing;              /* 먼저 끊긴 플레이어 */
    int64_t next_regen_ms;

    /* 체스: 판은 라운드가 바뀌어도 이어진다. 플레이어 0이 백. */
    int turn;
    int64_t turn_start_ms;
    int64_t turn_deadline_ms;
    int move_count;
    ChessMove moves[PROTO_MAX_MOVES];   /* 재접속한 클라이언트가 다시 두어 볼 기록 */
    Chess chess;   /* 수 검증과 잡힌 기물, 킹 잡기, 무승부는 서버가 엔진으로 판단한다 */

    /* 복싱: 판정은 진상현의 심판(boxing_ref)이 하고, 서버는 메시지를 바꿔 주고 게이지를 맞춘다 */
    BoxingRef ref;
    int boxing_rounds;        /* 복싱 라운드 수. 홀수 라운드는 빨강, 짝수는 파랑이 선공 */
    int first_attacker;       /* 이번 복싱 라운드 선공 (편 +1 빨강 / -1 파랑) */
    int resume_beat;          /* 일시 정지 뒤 이어서 시작할 박 (다음 마디 첫 박) */

    int winner;
    EndReason end_reason;
} Game;

void game_config_defaults(GameConfig *cfg);

void game_init(Game *g, const GameConfig *cfg, GameSendFn send, void *ctx);

/* 두 명이 모이면 호출. 첫 체스 라운드를 시작한다. */
void game_begin(Game *g, int64_t now);

/* 클라이언트 행동. 반환값이 0이 아니면 그 플레이어에게 보낼 ErrorCode. */
int game_on_move(Game *g, int player, const ChessMove *move, int64_t now);
/* BOX_THROW, BOX_DEFEND, BOX_COUNTER */
int game_on_box(Game *g, int player, uint8_t type, uint32_t beat, uint8_t action,
                uint8_t judge, int64_t now);

/* 매 루프마다 호출. 체스 시간 초과, 복싱 심판의 시간 초과·회복, 체스 중 회복을 처리한다. */
void game_tick(Game *g, int64_t now);

/* 다음 game_tick이 할 일이 생기기까지 남은 ms. 없으면 -1. */
int64_t game_next_deadline(const Game *g, int64_t now);

/* SIGALRM이 왔을 때 호출. 라운드 종료 또는 재접속 시간 초과를 처리한다. */
void game_on_alarm(Game *g, int64_t now);

void game_pause(Game *g, int missing, int64_t now);
void game_resume(Game *g, int64_t now);

void game_snapshot(const Game *g, int64_t now, GameSnapshot *snap);

#endif
