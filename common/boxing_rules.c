#include "boxing_rules.h"

/* 마디 번호. 준비 박(음수 박 포함)이면 -1 */
int boxing_bar_of(int beat) {
    if (beat < BOXING_INTRO_BEATS)
        return -1;
    return (beat - BOXING_INTRO_BEATS) / BOXING_BAR_BEATS;
}

/* 마디 안 박 0~9. 준비 박이면 -1 */
int boxing_bar_beat(int beat) {
    if (beat < BOXING_INTRO_BEATS)
        return -1;
    return (beat - BOXING_INTRO_BEATS) % BOXING_BAR_BEATS;
}

/* 그 박의 공격자 편. 짝수 마디는 선공, 홀수 마디는 후공. 준비 박이면 0 */
int boxing_attacker(int beat, int first_attacker) {
    int bar = boxing_bar_of(beat);
    if (bar < 0)
        return 0;
    return bar % 2 == 0 ? first_attacker : -first_attacker;
}

/* 고정 던지기 박(마디 안 0, 2, 4, 6박)인지. 공격자·던진 기록과 상관없이 박만 본다 */
int boxing_is_throw_beat(int beat) {
    int rel = boxing_bar_beat(beat);
    if (rel < BOXING_THROW_FIRST || rel > BOXING_THROW_LAST)
        return 0;
    return (rel - BOXING_THROW_FIRST) % BOXING_THROW_STEP == 0;
}

/*
 * 공격자가 이 박에 펀치를 던질 수 있는지. 공격자 확인은 boxing_attacker()로 따로 한다.
 * last_throw_beat: 마지막으로 던진 박 (Miss 포함), 없으면 음수.
 * 고정 던지기 박(마디 안 0, 2, 4, 6박)에서만 던지고, 같은 박에 두 번은 못 던진다.
 * 그래서 도착 박(2, 4, 6, 8박)과 카운터 찬스 박(도착 + 1)이 항상 같은 마디 안에 있고 서로 겹치지 않는다.
 */
int boxing_can_throw(int beat, int last_throw_beat) {
    if (!boxing_is_throw_beat(beat))
        return 0;
    if (last_throw_beat >= 0 && beat - last_throw_beat < BOXING_THROW_STEP)
        return 0;
    return 1;
}

int boxing_land_beat(int throw_beat) {
    return throw_beat + BOXING_TRAVEL_BEATS;
}

/* 고정 도착 박(마디 안 2, 4, 6, 8박)인지. 공격자는 따로 boxing_attacker()로 본다 */
int boxing_is_land_beat(int beat) {
    int rel = boxing_bar_beat(beat);
    if (rel < 0)
        return 0;
    return boxing_is_throw_beat(beat - BOXING_TRAVEL_BEATS) && rel >= BOXING_TRAVEL_BEATS;
}

/*
 * 마주 보고 있어서 좌우가 거울이다.
 * 상대 왼잽(Q)은 내 화면 오른쪽에서 오므로 왼쪽(A)으로, 오른잽(E)은 오른쪽(D)으로 피한다.
 */
BoxingAction boxing_correct_dodge(BoxingAction hand) {
    switch (hand) {
    case BOXING_ACT_JAB_L: return BOXING_ACT_DODGE_L;
    case BOXING_ACT_JAB_R: return BOXING_ACT_DODGE_R;
    default: return BOXING_ACT_NONE;
    }
}

/*
 * 잽 하나의 결과. hand는 BOXING_ACT_JAB_L / JAB_R.
 * 펀치 판정이 Miss이거나 hand가 잽이 아니면 헛손질.
 * 수비 판정이 Miss면 수비 행동이 없는 것으로 본다.
 * 맞는 쪽 회피 → 피함 + 카운터 찬스, 가드 → 줄어든 피해, 그 밖(반대쪽 회피, Q/W/E, 없음) → 맞음.
 */
BoxingOutcome boxing_resolve(BoxingAction hand, BoxingJudge throw_judge,
                             BoxingAction defense, BoxingJudge defense_judge) {
    BoxingOutcome out = { BOXING_WHIFF, 0, 0 };
    BoxingAction dodge = boxing_correct_dodge(hand);
    if (dodge == BOXING_ACT_NONE || throw_judge == BOXING_MISS)
        return out;

    int strong = throw_judge == BOXING_PERFECT;
    if (defense_judge == BOXING_MISS)
        defense = BOXING_ACT_NONE;

    if (defense == dodge) {
        out.kind = BOXING_DODGED;
        out.counter_chance = 1;
    } else if (defense == BOXING_ACT_GUARD) {
        out.kind = BOXING_GUARDED;
        out.damage = strong ? BOXING_GUARD_DAMAGE_PERFECT : BOXING_GUARD_DAMAGE_GOOD;
    } else {
        out.kind = BOXING_HIT;
        out.damage = strong ? BOXING_JAB_DAMAGE_PERFECT : BOXING_JAB_DAMAGE_GOOD;
    }
    return out;
}

/* 카운터 찬스 박의 W. 막을 수 없다. Miss면 헛손질 */
BoxingOutcome boxing_counter(BoxingJudge judge) {
    BoxingOutcome out = { BOXING_WHIFF, 0, 0 };
    if (judge == BOXING_MISS)
        return out;
    out.kind = BOXING_COUNTERED;
    out.damage = judge == BOXING_PERFECT ? BOXING_COUNTER_DAMAGE_PERFECT : BOXING_COUNTER_DAMAGE_GOOD;
    return out;
}

/* 잽·카운터를 날린 쪽 체력 비용. 서든데스에서는 비용이 없다 */
int boxing_punch_cost(int sudden_death) {
    return sudden_death ? 0 : BOXING_PUNCH_COST;
}

/* 맞은 쪽 체력 감소. 서든데스에서는 커진다 */
int boxing_damage(int damage, int sudden_death) {
    return sudden_death ? damage * BOXING_SUDDEN_DAMAGE_MULT : damage;
}

/*
 * 정신력 → 판정 범위 비율(%).
 * 70 이상 100%, 그 아래는 0에서 50%까지 직선으로 줄어든다 (정수 나눗셈).
 */
int boxing_window_percent(int mental) {
    if (mental >= BOXING_MENTAL_NARROW)
        return 100;
    if (mental <= 0)
        return BOXING_WINDOW_MIN_PERCENT;
    return BOXING_WINDOW_MIN_PERCENT
         + mental * (100 - BOXING_WINDOW_MIN_PERCENT) / BOXING_MENTAL_NARROW;
}

/* 게이지를 0~100으로 */
int boxing_clamp_gauge(int value) {
    if (value < 0)
        return 0;
    if (value > BOXING_GAUGE_MAX)
        return BOXING_GAUGE_MAX;
    return value;
}
