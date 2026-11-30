#ifndef BOXING_PLAY_H
#define BOXING_PLAY_H

#include "beat.h"
#include "boxing_rules.h"
#include "boxing_view.h" /* 자세·레인·장면 타입만 쓴다 (그리기 함수는 부르지 않는다) */

/*
 * 한 플레이어의 복싱 라운드 상태 (클라이언트 쪽).
 * 키 → 박 판정 → 보낼 메시지, 받은 메시지 → 들어오는 펀치·카운터 찬스·연출.
 * 네트워크와 화면을 모른다: 메시지는 BoxingMsg로 주고받고, 화면은 BoxingScene으로 채워 준다.
 */

#define BOXING_NO_BEAT (-1000000)      /* "박 없음" 표시 (모든 실제 박보다 작다) */
#define BOXING_PLAY_INCOMING_MAX 4
#define BOXING_PLAY_SOUND_MAX 8      /* 아직 가져가지 않은 소리 이벤트 (넘치면 오래된 것부터 버림) */
#define BOXING_SIDE_INDEX(side) ((side) > 0 ? 0 : 1) /* 게이지 배열 [0] 빨강, [1] 파랑 */

typedef enum {
    BOXING_MSG_NONE,
    BOXING_MSG_START,    /* 서버 → 둘: 라운드 시작·재개 */
    BOXING_MSG_THROW,    /* 공격자 → 서버: 펀치 */
    BOXING_MSG_INCOMING, /* 서버 → 둘: 펀치가 날아온다 (예고) */
    BOXING_MSG_DEFEND,   /* 수비자 → 서버: 도착 박의 반응 */
    BOXING_MSG_COUNTER,  /* 수비자 → 서버: 카운터 */
    BOXING_MSG_RESULT    /* 서버 → 둘: 판정 결과와 게이지 */
} BoxingMsgType;

/*
 * 복싱 메시지 하나 (클라이언트 안의 모양). 네트워크로 보낼 때는 클라이언트 메인이 common/ 형식으로 바꾼다.
 * 쓰는 필드는 종류마다 다르다 (아래 주석). 쓰지 않는 필드는 0.
 */
typedef struct {
    BoxingMsgType type;
    int side;              /* THROW·DEFEND·COUNTER: 보낸 편. INCOMING: 공격자. RESULT: 결과를 받은 편 (0이면 게이지만) */
    int beat;              /* THROW·INCOMING: 던진 박. DEFEND: 도착 박. COUNTER·RESULT: 그 박 */
    int land_beat;         /* INCOMING: 도착 박 */
    BoxingAction action;   /* THROW·INCOMING: 손. DEFEND: 회피·가드·NONE. COUNTER: COUNTER */
    BoxingJudge judge;     /* THROW·DEFEND·COUNTER: 판정. INCOMING: 펀치 세기 */
    BoxingResultKind kind; /* RESULT */
    int damage;            /* RESULT: side의 체력 감소 */
    int hp[2], mp[2];      /* START·RESULT: 두 사람 게이지 ([0] 빨강, [1] 파랑) */
    int winner;            /* RESULT: 경기가 끝났으면 이긴 편 (KO, 서든데스), 아니면 0 */
    int round;             /* START: HUD 라운드 번호 */
    int bpm;               /* START */
    int start_in_ms;       /* START: 받은 뒤 first_beat까지 */
    int first_beat;        /* START: 보통 0, 일시 정지 후 재개면 이어지는 박 */
    int end_beat;          /* START: 100, 서든데스는 0 (끝 없음) */
    int first_attacker;    /* START */
    int sudden_death;      /* START */
} BoxingMsg;

/* 소리 이벤트: 무슨 일이 났는지만 알리고, 어떤 소리를 낼지는 부르는 쪽(클라이언트 메인)이 정한다 */
typedef enum {
    BOXING_SOUND_BELL,    /* FIGHT(준비 4박째), 라운드 끝, KO */
    BOXING_SOUND_READY,   /* 준비 박 3, 2, 1 */
    BOXING_SOUND_PUNCH,   /* 잽·카운터가 맞음 (내가 맞든 상대가 맞든) */
    BOXING_SOUND_GUARD,   /* 가드에 막힘 */
    BOXING_SOUND_WHOOSH,  /* 회피, 헛손질 */
    BOXING_SOUND_PERFECT, /* 판정 문구와 같이 */
    BOXING_SOUND_GOOD,
    BOXING_SOUND_MISS,
    BOXING_SOUND_COUNTER  /* COUNTER CHANCE가 뜸 */
} BoxingSound;

typedef struct {
    int land_beat;              /* BOXING_NO_BEAT이면 빈 칸 */
    BoxingAction hand;          /* 공격자 손 (early면 아직 모름) */
    BoxingJudge power;          /* 펀치 세기 (GOOD / PERFECT) */
    int answered;               /* DEFEND를 보냈다 */
    int early;                  /* INCOMING보다 먼저 수비를 보냈다. INCOMING이 오면 아래 수비로 연출한다 */
    BoxingAction defense;       /* early: 보낸 수비 행동 */
    BoxingJudge defense_judge;  /* early: 보낸 수비 판정 */
} BoxingIncoming;

typedef struct {
    int land_beat;              /* BOXING_NO_BEAT이면 빈 칸 */
    BoxingAction hand;          /* 내 손 */
} BoxingMyPunch;

typedef struct {
    int my_side;
    int round;
    int started;
    Beat beat;
    int first_attacker, sudden_death, end_beat;
    int hp[2], mp[2];            /* 서버가 보낸 값 */
    int winner;

    int last_action_beat;        /* 한 박에 행동 하나 */
    int last_throw_beat;         /* 예고 1박 */
    int first_beat;              /* START의 first_beat. 이 박 전에는 키를 받지 않는다 (재개 카운트다운) */
    int counter_beat;            /* 카운터 찬스 박, 없으면 BOXING_NO_BEAT */
    BoxingIncoming incoming[BOXING_PLAY_INCOMING_MAX];
    BoxingMyPunch my_punch[BOXING_PLAY_INCOMING_MAX]; /* 내가 던져 날아가는 펀치 (연출용) */

    /* 연출 (끝나는 시각 ms) */
    BoxingMePose me_pose;
    int me_dir;
    long long me_until;
    BoxingOppPose opp_pose;
    int opp_dir;
    long long opp_until;
    long long hurt_until;
    int judge;
    long long judge_until;
    long long eng_until;         /* 한글 입력 경고 */
    long long opp_flash_until;   /* 상대 흰 번쩍 */
    long long whoosh_until;      /* 스치는 선 */
    int whoosh_dir;
    long long spark_until;       /* 가드 불꽃 */
    long long ko_at;             /* 승자가 나온 시각 (0이면 아직) */
    int last_offset;             /* 마지막 판정 차이 ms (디버그 표시) */

    BoxingSound sounds[BOXING_PLAY_SOUND_MAX]; /* 소리 이벤트 (boxing_play_take_sound로 가져간다) */
    int sound_count;
    int sound_beat;              /* 박 소리(준비 카운트, 종)를 낸 마지막 박 */
} BoxingPlay;

void boxing_play_init(BoxingPlay *p, int my_side);
int boxing_play_key(BoxingPlay *p, int key, long long now_ms, BoxingMsg *out);
int boxing_play_tick(BoxingPlay *p, long long now_ms, BoxingMsg *out);
void boxing_play_on_msg(BoxingPlay *p, const BoxingMsg *in, long long now_ms);
void boxing_play_scene(const BoxingPlay *p, long long now_ms, BoxingScene *s);
int boxing_play_take_sound(BoxingPlay *p, BoxingSound *out);

#endif
