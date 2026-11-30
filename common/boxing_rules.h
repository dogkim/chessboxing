#ifndef BOXING_RULES_H
#define BOXING_RULES_H

/*
 * 복싱 규칙: 박·마디·공격자, 던질 수 있는 박, 상성 판정, 데미지와 게이지 수치.
 * 서버, 클라이언트가 같이 쓴다. 시간·화면·네트워크를 모른다.
 * 편은 CHESS_WHITE(1, 빨강) / CHESS_BLACK(-1, 파랑)과 같은 값 ±1을 쓴다.
 */

/* 박과 마디 */
#define BOXING_BPM 180              /* 제안값. 복싱 곡은 모두 이 BPM */
#define BOXING_INTRO_BEATS 4        /* 준비 박 (3, 2, 1, FIGHT). 행동 없음 */
#define BOXING_BAR_BEATS 10         /* 마디마다 공격자가 바뀐다 */
#define BOXING_BARS_PER_ROUND 10
#define BOXING_ROUND_BEATS (BOXING_INTRO_BEATS + BOXING_BAR_BEATS * BOXING_BARS_PER_ROUND) /* 104박, 180 BPM이면 약 35초 */
#define BOXING_TRAVEL_BEATS 2       /* 던진 박 → 도착 박. 던진 다음 박은 예고 동작 */
/* 고정 던지기 박: 마디 안 0, 2, 4, 6박에만 던진다 (도착은 2, 4, 6, 8박). 턴당 최대 4번 */
#define BOXING_THROW_FIRST 0        /* 마디 안에서 처음 던질 수 있는 박 (0부터) */
#define BOXING_THROW_STEP 2         /* 던지는 박 간격 */
#define BOXING_THROW_LAST 6         /* 마디 안에서 던질 수 있는 마지막 박 */
#define BOXING_THROWS_PER_BAR ((BOXING_THROW_LAST - BOXING_THROW_FIRST) / BOXING_THROW_STEP + 1)
#define BOXING_START_DELAY_MS 3000  /* 제안값. 라운드 시작 메시지 → 0박 */

/* 판정 범위 */
#define BOXING_PERFECT_MS 30
#define BOXING_GOOD_MS 110
#define BOXING_MENTAL_NARROW 70        /* 제안값. 정신력이 이 아래면 범위가 좁아진다 */
#define BOXING_WINDOW_MIN_PERCENT 50   /* 제안값. 정신력 0일 때 범위 비율 */

/* 게이지 (제안값) */
#define BOXING_SUDDEN_DAMAGE_MULT 3     /* 서든데스에서 맞은 쪽 체력 감소 배수 */
#define BOXING_GAUGE_MAX 100
#define BOXING_JAB_DAMAGE_GOOD 4
#define BOXING_JAB_DAMAGE_PERFECT 6
#define BOXING_GUARD_DAMAGE_GOOD 1
#define BOXING_GUARD_DAMAGE_PERFECT 2
#define BOXING_COUNTER_DAMAGE_GOOD 4
#define BOXING_COUNTER_DAMAGE_PERFECT 6
#define BOXING_PUNCH_COST 1             /* 잽·카운터를 날릴 때마다 내 체력 (Miss 포함) */
#define BOXING_MENTAL_REGEN_PER_BAR 1   /* 마디가 끝날 때마다 두 사람 정신력 */

typedef enum { BOXING_MISS, BOXING_GOOD, BOXING_PERFECT } BoxingJudge;

typedef enum {
    BOXING_ACT_NONE,
    BOXING_ACT_JAB_L,   /* Q */
    BOXING_ACT_COUNTER, /* W */
    BOXING_ACT_JAB_R,   /* E */
    BOXING_ACT_DODGE_L, /* A */
    BOXING_ACT_GUARD,   /* S */
    BOXING_ACT_DODGE_R  /* D */
} BoxingAction;

typedef enum {
    BOXING_WHIFF,      /* 헛손질: 펀치가 나가지 않았거나 카운터가 Miss */
    BOXING_HIT,        /* 맞음 */
    BOXING_GUARDED,    /* 가드에 막힘 */
    BOXING_DODGED,     /* 피함 → 다음 박 카운터 찬스 */
    BOXING_COUNTERED   /* 카운터가 맞음 */
} BoxingResultKind;

typedef struct {
    BoxingResultKind kind;
    int damage;         /* 맞은 쪽 체력 감소 */
    int counter_chance; /* 1이면 수비자가 다음 박에 카운터를 칠 수 있다 */
} BoxingOutcome;

int boxing_bar_of(int beat);
int boxing_bar_beat(int beat);
int boxing_attacker(int beat, int first_attacker);
int boxing_is_throw_beat(int beat);
int boxing_can_throw(int beat, int last_throw_beat);
int boxing_land_beat(int throw_beat);
int boxing_is_land_beat(int beat);
BoxingAction boxing_correct_dodge(BoxingAction hand);
BoxingOutcome boxing_resolve(BoxingAction hand, BoxingJudge throw_judge,
                             BoxingAction defense, BoxingJudge defense_judge);
BoxingOutcome boxing_counter(BoxingJudge judge);
int boxing_punch_cost(int sudden_death);
int boxing_damage(int damage, int sudden_death);
int boxing_window_percent(int mental);
int boxing_clamp_gauge(int value);

#endif
