#ifndef BOXING_VIEW_H
#define BOXING_VIEW_H

#include <stddef.h>

#include "beat.h"
#include "render.h"

/*
 * 1인칭 복싱 화면. BoxingScene에 적힌 대로 캔버스에 그리기만 한다 (게임 규칙·입력은 모른다).
 * render_present()는 부르지 않는다. 메인 스레드에서만 부른다.
 */

#define BOXING_VIEW_LANE 4 /* 박자 레인에 넘기는 박 수 (lane_first부터) */

typedef enum {
    BOXING_OPP_IDLE,   /* 가드 자세 */
    BOXING_OPP_WINDUP, /* 예고: opp_dir 쪽 글러브를 뒤로 뺌 */
    BOXING_OPP_PUNCH,  /* 펀치: opp_dir 쪽 글러브가 opp_progress만큼 화면 앞으로 커짐 */
    BOXING_OPP_HIT,    /* 내 펀치에 맞음 */
    BOXING_OPP_GUARD,  /* 내 펀치를 막음 */
    BOXING_OPP_DODGE   /* 내 펀치를 피함: opp_dir 쪽으로 몸을 뺌 */
} BoxingOppPose;

typedef enum {
    BOXING_ME_IDLE,
    BOXING_ME_WINDUP,  /* me_dir 손을 뒤로 뺌 (던진 펀치가 도착하기 전) */
    BOXING_ME_JAB,     /* me_dir 손(-1 왼손, 1 오른손)을 me_progress만큼 뻗음 */
    BOXING_ME_DODGE,   /* me_dir 쪽으로 피함 (상대가 반대쪽으로 밀려 보인다) */
    BOXING_ME_GUARD,
    BOXING_ME_COUNTER  /* me_dir 손으로 크게 침 */
} BoxingMePose;

typedef enum {
    BOXING_LANE_NONE,     /* 그리지 않음 */
    BOXING_LANE_INTRO,    /* 준비 박 */
    BOXING_LANE_IDLE,     /* 할 일 없는 박 */
    BOXING_LANE_THROW,    /* 내가 던질 수 있는 박(내 턴의 고정 던지기 박)을 미리 알리는 노랑 */
    BOXING_LANE_INCOMING, /* 상대 펀치가 도착하는 박 */
    BOXING_LANE_COUNTER   /* 카운터 찬스 박 */
} BoxingLaneKind;

typedef struct {
    int my_side;            /* 1 빨강, -1 파랑 (CHESS_WHITE / CHESS_BLACK 값) */
    int round;              /* HUD의 R 번호 */
    int my_hp, my_mp;       /* 0~100 */
    int opp_hp, opp_mp;
    int role;               /* 1 ATTACK, -1 DEFEND, 0 표시 안 함 */

    BoxingOppPose opp_pose;
    int opp_dir;            /* -1 화면 왼쪽, 1 화면 오른쪽 */
    int opp_progress;       /* BOXING_OPP_PUNCH 진행 0~100 */

    BoxingMePose me_pose;
    int me_dir;             /* -1 왼쪽, 1 오른쪽 */
    int me_progress;        /* BOXING_ME_JAB 진행 0(제자리)~100(다 뻗음) */

    int hurt;               /* 1이면 붉은 화면 (팔레트의 맞은색) + 별 */
    int shake;              /* 화면 전체 x 흔들림 (픽셀, HUD 제외) */
    int judge;              /* -1 없음, 아니면 BoxingJudge (PERFECT/GOOD/MISS 문구) */
    int counter_chance;     /* 1이면 COUNTER CHANCE */
    int opp_flash;          /* 1이면 상대를 흰색으로 (내 펀치가 맞은 순간) */
    int whoosh_dir;         /* 펀치가 스쳐 지나가는 쪽 (-1 화면 왼쪽, 1 오른쪽), 0이면 없음. 스치는 선 */
    int spark;              /* 1이면 가운데 불꽃 (가드로 막은 순간) */
    int ko;                 /* 1 상대가 쓰러짐, -1 내가 쓰러짐, 0 없음 */
    int ko_progress;        /* 쓰러지는 진행 0~100 */
    const char *banner;     /* 가운데 큰 글자 ("3", "FIGHT"), NULL이면 없음 */
    const char *notice;     /* 작은 알림 ("ENG KEYS"), NULL이면 없음 */

    const Beat *beat;       /* 박자 레인. NULL이면 레인을 그리지 않는다 */
    long long now_ms;
    int lane_first;         /* lane[0]의 박 번호 */
    BoxingLaneKind lane[BOXING_VIEW_LANE];
} BoxingScene;

int boxing_view_load(const char *sprite_dir, char *err, size_t errlen);
void boxing_view_draw(const BoxingScene *s);

#endif
