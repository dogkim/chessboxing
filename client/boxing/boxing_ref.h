#ifndef BOXING_REF_H
#define BOXING_REF_H

#include "beat.h"
#include "boxing_play.h"
#include "boxing_rules.h"

/*
 * 복싱 심판: 서버가 할 복싱 판정을 순수 로직으로. 서버(김준석)가 그대로 쓴다 (팀이 원하면 common/으로 옮긴다). 시간·네트워크 함수를 부르지 않는다.
 * 받은 메시지마다 둘에게 보낼 메시지(INCOMING, RESULT)를 만든다.
 */

#define BOXING_REF_PENDING_MAX 4
#define BOXING_DEFEND_TIMEOUT_BEATS 2 /* 도착 박 + 2박까지 DEFEND가 없으면 반응 없음으로 판정 */

typedef struct {
    int used;
    int attacker;
    int land_beat;
    BoxingAction hand;
    BoxingJudge power;
} BoxingRefPunch;

typedef struct {
    Beat beat;                    /* 서버 박 시계 (시간 초과·지난 박 판단에만) */
    int first_attacker, sudden_death, end_beat;
    int first_beat;               /* START의 first_beat. 이 박 전의 THROW는 받지 않는다 (재개 카운트다운) */
    int hp[2], mp[2];
    int last_throw[2];            /* 편마다 마지막 던진 박 */
    BoxingRefPunch pending[BOXING_REF_PENDING_MAX];
    int counter_side, counter_beat; /* 카운터 찬스: counter_side가 counter_beat에 칠 수 있다 */
    int regen_bar;                /* 정신력 회복을 마친 마지막 마디 */
    int winner;                   /* 0 진행 중, 아니면 이긴 편 */
} BoxingRef;

void boxing_ref_make_start(BoxingMsg *m, int round, int first_attacker, int sudden_death,
                           const int hp[2], const int mp[2]);
void boxing_ref_start(BoxingRef *r, const BoxingMsg *start, long long now_ms);
int boxing_ref_receive(BoxingRef *r, const BoxingMsg *in, long long now_ms, BoxingMsg *out, int max);
int boxing_ref_tick(BoxingRef *r, long long now_ms, BoxingMsg *out, int max);

#endif
