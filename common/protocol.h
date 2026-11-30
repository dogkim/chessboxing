/*
 * 전송 형식:
 *   [본문 길이: 4바이트, 네트워크 바이트 순서][본문]
 *   본문의 첫 바이트는 메시지 종류(MsgType), 그 뒤는 종류별 필드다.
 *   정수는 htons/htonl로 바꿔서 한 필드씩 쓴다. 구조체를 그대로 보내지 않는다.
 *
 * 이 파일은 common/에 있으므로 바꿀 때는 팀 합의가 필요하다.
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#define PROTO_LEN_SIZE   4
#define PROTO_MAX_BODY   4096
#define PROTO_MAX_MOVES  512   /* STATE에 담는 체스 수 기록의 최대 개수 */

/*
 * 칸 번호 = 행 * 6 + 열. 행과 열은 체스 엔진(common/chess_rules.h)의
 * board[행][열]과 같다: 0행이 흑 쪽, 5행이 백 쪽.
 * 예) 백 킹 시작 칸 (5, 3) = 33, 흑 킹 시작 칸 (0, 3) = 3
 */
#define BOARD_SIDE       6
#define BOARD_SQUARES    (BOARD_SIDE * BOARD_SIDE)
#define SQUARE_PASS      255   /* STATE 기록에서 시간 초과로 차례가 넘어간 자리 (from = to = 255) */
#define SQUARE(r, c)     ((r) * BOARD_SIDE + (c))
#define SQUARE_ROW(sq)   ((sq) / BOARD_SIDE)
#define SQUARE_COL(sq)   ((sq) % BOARD_SIDE)

#define PLAYER_COUNT     2
#define WINNER_DRAW      2     /* GAME_OVER의 winner가 2면 무승부 */
#define NO_PLAYER_BYTE   255   /* BOX_RESULT의 target(게이지만 바뀜), winner(아직 진행 중) */

typedef enum {
    /* 클라이언트 -> 서버 */
    MSG_JOIN        = 1,   /* u32 token: 0이면 새 참가, 아니면 재접속 */
    MSG_CHESS_MOVE  = 2,   /* u8 from, u8 to, u8 promo, u8 captured */
    /* 3은 비워 둔다 */
    MSG_BOX_THROW   = 4,   /* 공격자: u32 beat, u8 action(JAB_L/JAB_R), u8 judge */
    MSG_BOX_DEFEND  = 6,   /* 수비자: u32 land_beat, u8 action(DODGE_L/DODGE_R/GUARD/NONE), u8 judge */
    MSG_BOX_COUNTER = 7,   /* 수비자: u32 beat, u8 judge */
    MSG_READY       = 8,   /* 본문 없음. 대기실에서 준비 완료. 두 사람 모두 보내면 경기 시작 */

    /* 서버 -> 클라이언트 */
    MSG_WELCOME     = 20,  /* u8 player, u32 token, u8 reconnected */
    MSG_LOBBY       = 21,  /* u8 joined0, joined1, ready0, ready1: 대기실 상태가 바뀔 때마다 */
    MSG_ROUND_START = 22,  /* u16 round_no, u8 kind, u16 seconds(0이면 제한 없음), u8 turn */
    MSG_CHESS_RELAY = 23,  /* u8 player, u8 from, u8 to, u8 promo, u8 captured */
    MSG_CHESS_TURN  = 24,  /* u8 turn, u8 timeout, u16 seconds */
    MSG_BOX_RESULT  = 25,  /* u8 target, u32 beat, u8 kind, u8 damage, u8 hp0, mp0, hp1, mp1, u8 winner */
    MSG_GAUGE       = 26,  /* u8 hp0, mp0, hp1, mp1 */
    MSG_PAUSE       = 28,  /* u8 missing, u16 wait_seconds */
    MSG_RESUME      = 29,  /* 본문 없음. 곧이어 ROUND_START가 다시 온다 */
    MSG_STATE       = 30,  /* 재접속한 클라이언트에게 보내는 경기 상태 전체 */
    MSG_GAME_OVER   = 31,  /* u8 winner, u8 reason */
    MSG_ERROR       = 32,  /* u8 code */
    MSG_BOX_START   = 33,  /* u16 round_no, u16 bpm, u16 start_in_ms, u32 first_beat, u32 end_beat,
                              u8 first_attacker, u8 sudden, u8 hp0, mp0, hp1, mp1 */
    MSG_BOX_INCOMING = 34  /* u8 attacker, u32 beat, u32 land_beat, u8 action, u8 judge(펀치 세기) */
} MsgType;

typedef enum {
    ROUND_NONE   = 0,
    ROUND_CHESS  = 1,
    ROUND_BOXING = 2,
    ROUND_SUDDEN = 3     /* 체스 무승부 뒤 복싱 서든데스 */
} RoundKind;

/* 키 배치(Q W E / A S D)와 같은 순서. common/boxing_rules.h의 BoxingAction과 같은 값 */
typedef enum {
    BOX_NONE    = 0,
    BOX_JAB_L   = 1,    /* Q */
    BOX_COUNTER = 2,    /* W: 회피에 성공한 다음 비트에만 유효 */
    BOX_JAB_R   = 3,    /* E */
    BOX_DODGE_L = 4,    /* A */
    BOX_GUARD   = 5,    /* S */
    BOX_DODGE_R = 6,    /* D */
    BOX_ACTION_COUNT
} BoxAction;

/* 비트 판정은 클라이언트가 하고 결과만 보낸다. BoxingJudge와 같은 값 */
typedef enum {
    JUDGE_MISS    = 0,
    JUDGE_GOOD    = 1,  /* ±110ms */
    JUDGE_PERFECT = 2   /* ±30ms */
} Judge;

/* BOX_RESULT의 kind. BoxingResultKind와 같은 값 */
typedef enum {
    BOX_WHIFF     = 0,  /* 헛손질, 또는 게이지만 바뀜 */
    BOX_HIT       = 1,
    BOX_GUARDED   = 2,
    BOX_DODGED    = 3,  /* 수비자가 다음 박에 카운터를 칠 수 있다 */
    BOX_COUNTERED = 4
} BoxResultKind;

/*
 * 체스 엔진의 CHESS_PAWN ~ CHESS_KING과 같은 번호 (6x6 미니체스라 비숍이 없다).
 * 서버는 컴파일할 때 두 값이 같은지 확인한다.
 */
typedef enum {
    PIECE_NONE   = 0,
    PIECE_PAWN   = 1,
    PIECE_KNIGHT = 2,
    PIECE_ROOK   = 3,
    PIECE_QUEEN  = 4,
    PIECE_KING   = 5,
    PIECE_COUNT
} PieceType;

typedef enum {
    END_NONE       = 0,
    END_KING       = 1,
    END_KO         = 2,  /* 체력 0 */
    END_MENTAL     = 3,  /* 정신력 0 (기권) */
    END_SUDDEN     = 4,  /* 서든데스에서 체력 0 */
    END_DRAW       = 5,
    END_DISCONNECT = 6   /* 재접속 제한 시간 초과 */
} EndReason;

typedef enum {
    ERR_FULL         = 1,
    ERR_NOT_YOUR_TURN = 2,
    ERR_WRONG_ROUND  = 3,  /* 지금 라운드에서 할 수 없는 행동 */
    ERR_BAD_MESSAGE  = 4,
    ERR_BAD_TOKEN    = 5,
    ERR_ILLEGAL_MOVE = 6
} ErrorCode;

/*
 * promo: 승진한 기물 (엔진은 폰이 끝에 닿으면 자동으로 퀸이 된다)
 * captured: 잡힌 기물. 서버가 엔진 판으로 다시 계산해서 덮어쓴다.
 */
typedef struct {
    uint8_t from, to, promo, captured;
} ChessMove;

typedef struct {
    uint16_t round_no;
    uint8_t  kind;
    uint16_t remaining;      /* 라운드 남은 초 */
    uint8_t  turn;
    uint8_t  hp[PLAYER_COUNT];
    uint8_t  mp[PLAYER_COUNT];
    uint8_t  paused;
    uint16_t move_count;
    ChessMove moves[PROTO_MAX_MOVES];
} GameSnapshot;

/* 디코딩한 메시지 하나. type에 맞는 union 필드만 의미가 있다. */
typedef struct {
    uint8_t type;
    union {
        struct { uint32_t token; } join;
        ChessMove move;
        struct { uint32_t beat; uint8_t action, judge; } box;   /* THROW, DEFEND, COUNTER(action 없음) */
        struct { uint8_t player; uint32_t token; uint8_t reconnected; } welcome;
        struct { uint16_t round_no; uint8_t kind; uint16_t seconds; uint8_t turn; } round;
        struct { uint8_t player; ChessMove move; } relay;
        struct { uint8_t turn, timeout; uint16_t seconds; } turn;
        struct {
            uint8_t target; uint32_t beat; uint8_t kind, damage;
            uint8_t hp[PLAYER_COUNT], mp[PLAYER_COUNT]; uint8_t winner;
        } box_result;
        struct {
            uint16_t round_no, bpm, start_in_ms; uint32_t first_beat, end_beat;
            uint8_t first_attacker, sudden; uint8_t hp[PLAYER_COUNT], mp[PLAYER_COUNT];
        } box_start;
        struct { uint8_t attacker; uint32_t beat, land_beat; uint8_t action, judge; } incoming;
        struct { uint8_t hp[PLAYER_COUNT], mp[PLAYER_COUNT]; } gauge;
        struct { uint8_t joined[PLAYER_COUNT], ready[PLAYER_COUNT]; } lobby;
        struct { uint8_t missing; uint16_t wait_seconds; } pause;
        GameSnapshot state;
        struct { uint8_t winner, reason; } over;
        struct { uint8_t code; } error;
    } u;
} Message;

/*
 * msg를 [길이][본문] 형태로 buf에 쓴다.
 * 성공하면 쓴 바이트 수, buf가 작거나 종류를 모르면 -1.
 */
int proto_encode(const Message *msg, uint8_t *buf, size_t cap);

/*
 * 길이 필드를 뺀 본문 len바이트를 msg로 읽는다.
 * 성공 0, 형식이 틀리면 -1.
 */
int proto_decode(const uint8_t *body, size_t len, Message *msg);

#endif
