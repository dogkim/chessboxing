#include "boxing_ref.h"

#include <string.h>

static int idx(int side) {
    return BOXING_SIDE_INDEX(side);
}

static int is_side(int side) {
    return side == 1 || side == -1;
}

/* 서버가 라운드 시작에 보낼 START. 시간 값은 기본 설정값 */
void boxing_ref_make_start(BoxingMsg *m, int round, int first_attacker, int sudden_death,
                           const int hp[2], const int mp[2]) {
    memset(m, 0, sizeof(*m));
    m->type = BOXING_MSG_START;
    m->round = round;
    m->bpm = BOXING_BPM;
    m->start_in_ms = BOXING_START_DELAY_MS;
    m->first_beat = 0;
    m->end_beat = sudden_death ? 0 : BOXING_ROUND_BEATS;
    m->first_attacker = first_attacker;
    m->sudden_death = sudden_death;
    for (int i = 0; i < 2; i++) {
        m->hp[i] = hp[i];
        m->mp[i] = mp[i];
    }
}

/* START를 보낸 시각(now_ms)으로 심판의 박 시계를 맞춘다. 클라이언트는 받은 시각으로 같은 계산을 한다 */
void boxing_ref_start(BoxingRef *r, const BoxingMsg *m, long long now) {
    Beat zero;
    memset(r, 0, sizeof(*r));
    beat_start(&zero, m->bpm, 0);
    beat_start(&r->beat, m->bpm, now + m->start_in_ms - beat_time(&zero, m->first_beat));
    r->first_attacker = m->first_attacker;
    r->first_beat = m->first_beat;
    r->sudden_death = m->sudden_death;
    r->end_beat = m->end_beat;
    for (int i = 0; i < 2; i++) {
        r->hp[i] = m->hp[i];
        r->mp[i] = m->mp[i];
        r->last_throw[i] = BOXING_NO_BEAT;
    }
    r->counter_beat = BOXING_NO_BEAT;
    /* 회복을 마친 마지막 마디: 처음이면 -1, 재개(first_beat > 0)면 이미 지난 마디까지 */
    int bar = boxing_bar_of(m->first_beat);
    r->regen_bar = (bar < 0 ? 0 : bar) - 1;
}

/* 게이지를 바꾼 뒤: KO면 상대 승리 */
static void check_ko(BoxingRef *r) {
    if (r->winner)
        return;
    if (r->hp[0] <= 0)
        r->winner = -1;
    else if (r->hp[1] <= 0)
        r->winner = 1;
}

static void hurt(BoxingRef *r, int side, int amount) {
    r->hp[idx(side)] = boxing_clamp_gauge(r->hp[idx(side)] - amount);
}

/* 결과 메시지 하나 (게이지·승자는 지금 값) */
static int push_result(BoxingRef *r, BoxingMsg *out, int max, int n,
                       int side, int beat, BoxingResultKind kind, int damage) {
    if (n >= max)
        return n;
    BoxingMsg *m = &out[n];
    memset(m, 0, sizeof(*m));
    m->type = BOXING_MSG_RESULT;
    m->side = side;
    m->beat = beat;
    m->kind = kind;
    m->damage = damage;
    for (int i = 0; i < 2; i++) {
        m->hp[i] = r->hp[i];
        m->mp[i] = r->mp[i];
    }
    m->winner = r->winner;
    return n + 1;
}

/* 펀치 하나를 수비 행동으로 판정한다 */
static int resolve_punch(BoxingRef *r, BoxingRefPunch *p, BoxingAction defense, BoxingJudge j,
                         BoxingMsg *out, int max, int n) {
    int defender = -p->attacker;
    BoxingOutcome o = boxing_resolve(p->hand, p->power, defense, j);
    int damage = boxing_damage(o.damage, r->sudden_death);
    p->used = 0;
    hurt(r, defender, damage);
    if (o.counter_chance) {
        r->counter_side = defender;
        r->counter_beat = p->land_beat + 1;
    }
    check_ko(r);
    return push_result(r, out, max, n, defender, p->land_beat, o.kind, damage);
}

static int on_throw(BoxingRef *r, const BoxingMsg *in, long long now, BoxingMsg *out, int max) {
    int s = in->side, b = in->beat;
    if (in->action != BOXING_ACT_JAB_L && in->action != BOXING_ACT_JAB_R)
        return 0;
    if (boxing_attacker(b, r->first_attacker) != s || !boxing_can_throw(b, r->last_throw[idx(s)]))
        return 0;
    if (b < r->first_beat || (r->end_beat > 0 && b >= r->end_beat))
        return 0;
    if (now > beat_time(&r->beat, boxing_land_beat(b)))
        return 0; /* 도착 박이 지난 펀치 */

    r->last_throw[idx(s)] = b;
    hurt(r, s, boxing_punch_cost(r->sudden_death));
    check_ko(r);
    if (in->judge == BOXING_MISS)
        return push_result(r, out, max, 0, -s, b, BOXING_WHIFF, 0);

    BoxingRefPunch *p = NULL;
    for (int i = 0; i < BOXING_REF_PENDING_MAX && !p; i++)
        if (!r->pending[i].used)
            p = &r->pending[i];
    if (!p)
        return 0; /* 마디마다 최대 4개라 보통 없다 */
    p->used = 1;
    p->attacker = s;
    p->land_beat = boxing_land_beat(b);
    p->hand = in->action;
    p->power = in->judge;

    int n = 0;
    if (max > 0) {
        BoxingMsg *m = &out[n++];
        memset(m, 0, sizeof(*m));
        m->type = BOXING_MSG_INCOMING;
        m->side = s;
        m->beat = b;
        m->land_beat = p->land_beat;
        m->action = p->hand;
        m->judge = p->power;
    }
    if (r->winner) /* 펀치 비용으로 체력 0 */
        n = push_result(r, out, max, n, 0, b, BOXING_WHIFF, 0);
    return n;
}

/* 수비 하나. 그 도착 박의 펀치가 있으면 바로 판정하고, 없으면 버린다 */
static int on_defend(BoxingRef *r, const BoxingMsg *in, BoxingMsg *out, int max) {
    for (int i = 0; i < BOXING_REF_PENDING_MAX; i++) {
        BoxingRefPunch *p = &r->pending[i];
        if (p->used && p->attacker == -in->side && p->land_beat == in->beat)
            return resolve_punch(r, p, in->action, in->judge, out, max, 0);
    }
    return 0;
}

static int on_counter(BoxingRef *r, const BoxingMsg *in, BoxingMsg *out, int max) {
    int s = in->side;
    if (r->counter_side != s || r->counter_beat != in->beat)
        return 0;
    r->counter_beat = BOXING_NO_BEAT;
    r->counter_side = 0;
    BoxingOutcome o = boxing_counter(in->judge);
    int damage = boxing_damage(o.damage, r->sudden_death);
    hurt(r, s, boxing_punch_cost(r->sudden_death));
    hurt(r, -s, damage);
    check_ko(r);
    return push_result(r, out, max, 0, -s, in->beat, o.kind, damage);
}

/*
 * 클라이언트가 보낸 메시지 하나 (THROW, DEFEND, COUNTER). 둘에게 보낼 메시지를 out에 넣고 개수를 돌려준다.
 * 규칙에 맞지 않는 메시지(공격자가 아님, 고정 던지기 박이 아님, 도착 박이 지난 펀치, 찬스가 아닌 카운터)는 0.
 * DEFEND는 그 도착 박의 펀치(INCOMING을 보낸 THROW)가 있을 때만 판정한다. 없는 펀치의 DEFEND는 버린다.
 * 경기가 끝났으면(winner) 아무것도 받지 않는다.
 */
int boxing_ref_receive(BoxingRef *r, const BoxingMsg *in, long long now, BoxingMsg *out, int max) {
    if (r->winner || !is_side(in->side))
        return 0;
    switch (in->type) {
    case BOXING_MSG_THROW: return on_throw(r, in, now, out, max);
    case BOXING_MSG_DEFEND: return on_defend(r, in, out, max);
    case BOXING_MSG_COUNTER: return on_counter(r, in, out, max);
    default: return 0;
    }
}

/*
 * 주기적으로 부른다: 도착 박 + 2박까지 DEFEND가 없는 펀치는 반응 없음으로 판정,
 * 지난 카운터 찬스는 지우고, 마디가 끝날 때마다 두 사람 정신력 회복(서든데스 제외, 게이지만 보내는 RESULT).
 */
int boxing_ref_tick(BoxingRef *r, long long now, BoxingMsg *out, int max) {
    int n = 0;
    if (r->winner)
        return 0;
    for (int i = 0; i < BOXING_REF_PENDING_MAX && n < max; i++) {
        BoxingRefPunch *p = &r->pending[i];
        if (p->used && now > beat_time(&r->beat, p->land_beat + BOXING_DEFEND_TIMEOUT_BEATS))
            n = resolve_punch(r, p, BOXING_ACT_NONE, BOXING_MISS, out, max, n);
    }
    int current = beat_floor(&r->beat, now);
    if (r->counter_beat != BOXING_NO_BEAT && current > r->counter_beat + 1) {
        r->counter_beat = BOXING_NO_BEAT;
        r->counter_side = 0;
    }
    if (!r->sudden_death && !r->winner) {
        int bar = boxing_bar_of(current) - 1; /* 다 끝난 마지막 마디 */
        if (r->end_beat > 0 && current >= r->end_beat)
            bar = boxing_bar_of(r->end_beat - 1);
        if (bar > r->regen_bar && n < max) {
            int bars = bar - r->regen_bar;
            r->regen_bar = bar;
            for (int i = 0; i < 2; i++)
                r->mp[i] = boxing_clamp_gauge(r->mp[i] + BOXING_MENTAL_REGEN_PER_BAR * bars);
            n = push_result(r, out, max, n, 0, current, BOXING_WHIFF, 0);
        }
    }
    return n;
}
