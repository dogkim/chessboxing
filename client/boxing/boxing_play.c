#include "boxing_play.h"

#include <string.h>

/* 연출 시간 (ms, 제안값) */
#define POSE_MS 250       /* 내 동작, 상대 반응 */
#define JUDGE_MS 400      /* 판정 문구 */
#define HURT_MS 250       /* 붉은 화면 */
#define PUNCH_MS 300      /* 상대 글러브가 커지는 시간 (도착 박 직전) */
#define ENG_MS 1500       /* 한글 입력 경고 */
#define SHAKE_FRAME_MS 33 /* 붉은 화면 흔들림 주기 */
#define JAB_SNAP_MS 100   /* 도착 박 이만큼 전부터 한 번에 뻗는다 */
#define JAB_HOLD_MS 200   /* 도착 박 뒤 뻗은 채로 있는 시간 */
#define FOLLOW_MS 150     /* 상대 펀치가 도착 박 뒤 다 뻗은 채로 있는 시간 */
#define FLASH_MS 120      /* 내 펀치가 맞은 순간 상대 흰 번쩍 */
#define WHOOSH_MS 200     /* 피했을 때 스치는 선 */
#define SPARK_MS 150      /* 막았을 때 불꽃 */
#define ROLE_SHOW_BEATS 3 /* 턴이 시작되고 ATTACK·DEFEND를 보여 주는 박 수 */
#define KO_MS 800         /* 쓰러지는 시간 */

static int idx(int side) {
    return BOXING_SIDE_INDEX(side);
}

/* 키 → 행동. 복싱 키가 아니면 NONE */
static BoxingAction action_of_key(int key) {
    switch (key) {
    case 'q': case 'Q': return BOXING_ACT_JAB_L;
    case 'w': case 'W': return BOXING_ACT_COUNTER;
    case 'e': case 'E': return BOXING_ACT_JAB_R;
    case 'a': case 'A': return BOXING_ACT_DODGE_L;
    case 's': case 'S': return BOXING_ACT_GUARD;
    case 'd': case 'D': return BOXING_ACT_DODGE_R;
    default: return BOXING_ACT_NONE;
    }
}

/* 공격자 손 → 내 화면에서 오는 쪽. 마주 보고 있어서 왼손(Q)은 화면 오른쪽(+1) */
static int screen_dir_of_hand(BoxingAction hand) {
    return hand == BOXING_ACT_JAB_L ? 1 : -1;
}

/* 판정 범위(Good)의 반쪽 ms. 내 정신력으로 줄어든다 */
static int good_window_ms(const BoxingPlay *p) {
    return BOXING_GOOD_MS * boxing_window_percent(p->mp[idx(p->my_side)]) / 100;
}

static void set_me(BoxingPlay *p, BoxingMePose pose, int dir, long long now) {
    p->me_pose = pose;
    p->me_dir = dir;
    p->me_until = now + POSE_MS;
}

static void set_opp(BoxingPlay *p, BoxingOppPose pose, int dir, long long now) {
    p->opp_pose = pose;
    p->opp_dir = dir;
    p->opp_until = now + POSE_MS;
}

static void clear_incoming(BoxingPlay *p) {
    for (int i = 0; i < BOXING_PLAY_INCOMING_MAX; i++) {
        p->incoming[i].land_beat = BOXING_NO_BEAT;
        p->my_punch[i].land_beat = BOXING_NO_BEAT;
    }
}

/* 내가 던진 펀치를 기억한다 (도착 박까지 글러브를 뒤로 뺐다가 도착 박에 뻗는다) */
static void add_my_punch(BoxingPlay *p, int land_beat, BoxingAction hand) {
    BoxingMyPunch *slot = &p->my_punch[0];
    for (int i = 0; i < BOXING_PLAY_INCOMING_MAX; i++) {
        if (p->my_punch[i].land_beat == BOXING_NO_BEAT) {
            slot = &p->my_punch[i];
            break;
        }
        if (p->my_punch[i].land_beat < slot->land_beat)
            slot = &p->my_punch[i];
    }
    slot->land_beat = land_beat;
    slot->hand = hand;
}

static BoxingIncoming *find_incoming(BoxingPlay *p, int land_beat) {
    for (int i = 0; i < BOXING_PLAY_INCOMING_MAX; i++)
        if (p->incoming[i].land_beat == land_beat)
            return &p->incoming[i];
    return NULL;
}

/* 새 펀치 칸: 빈 칸, 없으면 가장 오래된 칸 (마디마다 최대 4개라 보통 빈 칸이 있다) */
static BoxingIncoming *new_incoming(BoxingPlay *p) {
    BoxingIncoming *in = find_incoming(p, BOXING_NO_BEAT);
    if (in)
        return in;
    in = &p->incoming[0];
    for (int i = 1; i < BOXING_PLAY_INCOMING_MAX; i++)
        if (p->incoming[i].land_beat < in->land_beat)
            in = &p->incoming[i];
    return in;
}

/* 아직 기본값이 없는 상태 (START 전) */
void boxing_play_init(BoxingPlay *p, int my_side) {
    memset(p, 0, sizeof(*p));
    p->my_side = my_side;
    p->round = 1;
    p->hp[0] = p->hp[1] = p->mp[0] = p->mp[1] = BOXING_GAUGE_MAX;
    p->judge = -1;
    p->last_action_beat = BOXING_NO_BEAT;
    p->last_throw_beat = BOXING_NO_BEAT;
    p->counter_beat = BOXING_NO_BEAT;
    clear_incoming(p);
}

static void start_round(BoxingPlay *p, const BoxingMsg *m, long long now) {
    int side = p->my_side;
    boxing_play_init(p, side);
    Beat zero;
    beat_start(&zero, m->bpm, 0);
    p->started = 1;
    p->round = m->round;
    p->first_attacker = m->first_attacker;
    p->sudden_death = m->sudden_death;
    p->end_beat = m->end_beat;
    p->first_beat = m->first_beat;
    p->sound_beat = m->first_beat - 1; /* 재개면 카운트 없이 */
    for (int i = 0; i < 2; i++) {
        p->hp[i] = m->hp[i];
        p->mp[i] = m->mp[i];
    }
    /* 받은 시각 + start_in_ms에 first_beat가 오도록 0박 시각을 정한다 */
    beat_start(&p->beat, m->bpm, now + m->start_in_ms - beat_time(&zero, m->first_beat));
}

/* 소리 이벤트 하나. 가득 차면 가장 오래된 것을 버린다 */
static void push_sound(BoxingPlay *p, BoxingSound s) {
    if (p->sound_count == BOXING_PLAY_SOUND_MAX) {
        memmove(p->sounds, p->sounds + 1, sizeof(p->sounds[0]) * (BOXING_PLAY_SOUND_MAX - 1));
        p->sound_count--;
    }
    p->sounds[p->sound_count++] = s;
}

/* 판정 하나를 보여 주고 소리를 낸다 */
static void record_judge(BoxingPlay *p, BoxingJudge j, long long now) {
    static const BoxingSound judge_sound[] = { BOXING_SOUND_MISS, BOXING_SOUND_GOOD, BOXING_SOUND_PERFECT };
    push_sound(p, judge_sound[j]);
    p->judge = (int)j;
    p->judge_until = now + JUDGE_MS;
}

/*
 * 들어오는 펀치에 반응한다 (키로 반응했거나, 판정 범위가 닫혀 반응 없음으로).
 * 서버와 같은 boxing_resolve()로 결과를 미리 계산해 맞음·피함 연출을 바로 보여 준다. 게이지는 RESULT를 기다린다.
 * 맞으면 타이밍이 맞았어도 행동 실패라 MISS로 보여 주고 센다.
 * 판정 문구와 소리는 여기서 한 번만 낸다 (INCOMING보다 먼저 보낸 수비도 INCOMING이 온 뒤 여기서).
 */
static void answer(BoxingPlay *p, BoxingIncoming *in, BoxingAction defense, BoxingJudge j, long long now) {
    BoxingOutcome o = boxing_resolve(in->hand, in->power, defense, j);
    in->answered = 1;
    if (o.kind == BOXING_HIT) {
        p->hurt_until = now + HURT_MS;
        push_sound(p, BOXING_SOUND_PUNCH);
        j = BOXING_MISS;
    }
    if (o.counter_chance) {
        p->counter_beat = in->land_beat + 1;
        p->whoosh_until = now + WHOOSH_MS; /* 펀치가 옆으로 스쳐 간다 */
        p->whoosh_dir = screen_dir_of_hand(in->hand);
        push_sound(p, BOXING_SOUND_WHOOSH);
        push_sound(p, BOXING_SOUND_COUNTER);
    }
    if (o.kind == BOXING_GUARDED) {
        p->spark_until = now + SPARK_MS;
        push_sound(p, BOXING_SOUND_GUARD);
    }
    record_judge(p, j, now);
}

/*
 * 키 하나. 복싱 키(Q W E A S D, 대소문자)가 아니면 0.
 * 한 박에 행동 하나, 역할에 맞지 않는 키(수비 마디의 잽, 공격 마디의 회피·가드, 찬스가 아닌 박의 카운터,
 * 던질 수 없는 박의 잽)는 판정 없이 무시한다.
 * 보낼 메시지(THROW, COUNTER, 도착 박의 DEFEND)가 생기면 out에 채우고 1.
 * 상대 턴의 고정 도착 박(마디 안 2, 4, 6, 8박)이면 INCOMING을 아직 못 받았어도 수비 키를 판정해 DEFEND를 보낸다.
 * INCOMING이 늦게 오면 그때 그 수비로 연출(피함·막음·맞음)을 보여 준다.
 * 0x80~0xFF 바이트(한글 입력)는 ENG KEYS 경고를 띄운다.
 */
int boxing_play_key(BoxingPlay *p, int key, long long now, BoxingMsg *out) {
    if (key >= 0x80 && key <= 0xFF) {
        p->eng_until = now + ENG_MS;
        return 0;
    }
    BoxingAction a = action_of_key(key);
    if (a == BOXING_ACT_NONE || !p->started || p->winner)
        return 0;

    int offset;
    int b = beat_nearest(&p->beat, now, &offset);
    if (b < (p->first_beat > BOXING_INTRO_BEATS ? p->first_beat : BOXING_INTRO_BEATS)
        || (p->end_beat > 0 && b >= p->end_beat) || b == p->last_action_beat)
        return 0;

    int me = p->my_side;
    int my_attack = boxing_attacker(b, p->first_attacker) == me;
    int is_jab = a == BOXING_ACT_JAB_L || a == BOXING_ACT_JAB_R;
    if (is_jab && (!my_attack || !boxing_can_throw(b, p->last_throw_beat)))
        return 0;
    if (a == BOXING_ACT_COUNTER && b != p->counter_beat)
        return 0;
    if ((a == BOXING_ACT_DODGE_L || a == BOXING_ACT_DODGE_R || a == BOXING_ACT_GUARD) && my_attack)
        return 0;

    BoxingJudge j = beat_judge(offset, boxing_window_percent(p->mp[idx(me)]));
    p->last_action_beat = b;
    p->last_offset = offset;

    memset(out, 0, sizeof(*out));
    out->side = me;
    out->beat = b;
    out->action = a;
    out->judge = j;

    if (is_jab) {
        p->last_throw_beat = b;
        if (j == BOXING_MISS) {
            set_me(p, BOXING_ME_JAB, a == BOXING_ACT_JAB_L ? -1 : 1, now); /* 헛손질: 바로 짧게 */
            push_sound(p, BOXING_SOUND_WHOOSH);
        } else
            add_my_punch(p, boxing_land_beat(b), a);                       /* 도착 박에 뻗는다 */
        record_judge(p, j, now);
        out->type = BOXING_MSG_THROW;
        return 1;
    }
    if (a == BOXING_ACT_COUNTER) {
        p->counter_beat = BOXING_NO_BEAT;
        set_me(p, BOXING_ME_COUNTER, 1, now);
        record_judge(p, j, now);
        out->type = BOXING_MSG_COUNTER;
        return 1;
    }

    if (a == BOXING_ACT_GUARD)
        set_me(p, BOXING_ME_GUARD, 0, now);
    else
        set_me(p, BOXING_ME_DODGE, a == BOXING_ACT_DODGE_L ? -1 : 1, now);
    BoxingIncoming *in = find_incoming(p, b);
    if (!in && boxing_is_land_beat(b) && !my_attack) {
        /* 상대 턴의 고정 도착 박: INCOMING이 아직 안 왔어도 수비를 먼저 보낸다. 문구·소리는 INCOMING이 오면 */
        in = new_incoming(p);
        memset(in, 0, sizeof(*in));
        in->land_beat = b;
        in->early = 1;
        in->defense = a;
        in->defense_judge = j;
        in->answered = 1;
        out->type = BOXING_MSG_DEFEND;
        return 1;
    }
    if (!in || in->answered || in->early) {
        record_judge(p, j, now); /* 이 박에 오는 펀치가 없으면 모습과 판정만 */
        return 0;
    }
    answer(p, in, a, j, now);
    out->type = BOXING_MSG_DEFEND;
    return 1;
}

/*
 * 프레임마다 부른다. 판정 범위가 닫혔는데 반응하지 않은 펀치가 있으면 DEFEND(NONE)를 채우고 1
 * (MISS로 세고 맞음 연출). INCOMING을 받은 펀치에만 한다 (INCOMING이 없는 도착 박은 자동으로 보내지 않는다).
 * 보낼 것이 여러 개일 수 있으니 0이 나올 때까지 부른다.
 */
/* 박을 넘을 때 나는 소리: 준비 박 0~2 카운트, 3(FIGHT) 종, 라운드 끝 박 종. 밀렸으면 마지막 박만 */
static void beat_sounds(BoxingPlay *p, int current) {
    if (current - p->sound_beat > 2)
        p->sound_beat = current - 1;
    while (p->sound_beat < current) {
        int b = ++p->sound_beat;
        if (b >= 0 && b < BOXING_INTRO_BEATS - 1)
            push_sound(p, BOXING_SOUND_READY);
        else if (b == BOXING_INTRO_BEATS - 1 || (p->end_beat > 0 && b == p->end_beat))
            push_sound(p, BOXING_SOUND_BELL);
    }
}

int boxing_play_tick(BoxingPlay *p, long long now, BoxingMsg *out) {
    if (!p->started || p->winner)
        return 0; /* 경기가 끝나면 남은 펀치에 답하지 않는다 */
    int good = good_window_ms(p);
    int current = beat_floor(&p->beat, now);
    beat_sounds(p, current);

    for (int i = 0; i < BOXING_PLAY_INCOMING_MAX; i++)
        if (p->my_punch[i].land_beat != BOXING_NO_BEAT && p->my_punch[i].land_beat < current - 1)
            p->my_punch[i].land_beat = BOXING_NO_BEAT;

    for (int i = 0; i < BOXING_PLAY_INCOMING_MAX; i++) {
        BoxingIncoming *in = &p->incoming[i];
        if (in->land_beat == BOXING_NO_BEAT)
            continue;
        if (in->answered) {
            if (in->land_beat < current - 1)
                in->land_beat = BOXING_NO_BEAT; /* 지난 펀치 비우기 */
            continue;
        }
        if (now > beat_time(&p->beat, in->land_beat) + good) {
            answer(p, in, BOXING_ACT_NONE, BOXING_MISS, now);
            memset(out, 0, sizeof(*out));
            out->type = BOXING_MSG_DEFEND;
            out->side = p->my_side;
            out->beat = in->land_beat;
            out->action = BOXING_ACT_NONE;
            out->judge = BOXING_MISS;
            return 1;
        }
    }
    if (p->counter_beat != BOXING_NO_BEAT && now > beat_time(&p->beat, p->counter_beat) + good)
        p->counter_beat = BOXING_NO_BEAT;
    return 0;
}

static void on_result(BoxingPlay *p, const BoxingMsg *m, long long now) {
    for (int i = 0; i < 2; i++) {
        p->hp[i] = m->hp[i];
        p->mp[i] = m->mp[i];
    }
    if (m->winner && !p->winner) {
        p->winner = m->winner;
        p->ko_at = now;
        push_sound(p, BOXING_SOUND_BELL);
    }
    if (m->side == 0)
        return; /* 게이지만 (마디 끝 회복 등) */

    if (m->side == p->my_side) {
        if (m->kind == BOXING_HIT || m->kind == BOXING_COUNTERED) {
            p->hurt_until = now + HURT_MS;
            if (m->kind == BOXING_COUNTERED)
                push_sound(p, BOXING_SOUND_PUNCH); /* 맞은 잽 소리는 답할 때 이미 냈다 */
        }
        return;
    }

    /* 내 펀치에 대한 상대 반응. 상대가 피하는 쪽은 내 손의 반대쪽 화면 */
    switch (m->kind) {
    case BOXING_HIT:
    case BOXING_COUNTERED:
        set_opp(p, BOXING_OPP_HIT, 0, now);
        p->opp_flash_until = now + FLASH_MS;
        push_sound(p, BOXING_SOUND_PUNCH);
        break;
    case BOXING_GUARDED:
        set_opp(p, BOXING_OPP_GUARD, 0, now);
        push_sound(p, BOXING_SOUND_GUARD);
        break;
    case BOXING_DODGED:
        for (int i = 0; i < BOXING_PLAY_INCOMING_MAX; i++) /* 도착 박이 m->beat인 내 펀치의 손 */
            if (p->my_punch[i].land_beat == m->beat)
                set_opp(p, BOXING_OPP_DODGE, p->my_punch[i].hand == BOXING_ACT_JAB_L ? 1 : -1, now);
        push_sound(p, BOXING_SOUND_WHOOSH);
        break;
    default:
        break;
    }
}

/* 서버에서 온 메시지. 내 펀치의 INCOMING과 헛손질은 무시한다 */
void boxing_play_on_msg(BoxingPlay *p, const BoxingMsg *m, long long now) {
    switch (m->type) {
    case BOXING_MSG_START:
        start_round(p, m, now);
        break;
    case BOXING_MSG_INCOMING: {
        if (!p->started || m->side == p->my_side || m->judge == BOXING_MISS)
            break;
        BoxingIncoming *in = find_incoming(p, m->land_beat);
        if (in && in->early) {
            /* 수비를 먼저 보냈다: 이제 손과 세기를 알았으니 그 수비로 연출한다 */
            in->early = 0;
            in->hand = m->action;
            in->power = m->judge;
            answer(p, in, in->defense, in->defense_judge, now);
            break;
        }
        if (!in)
            in = new_incoming(p);
        memset(in, 0, sizeof(*in));
        in->land_beat = m->land_beat;
        in->hand = m->action;
        in->power = m->judge;
        break;
    }
    case BOXING_MSG_RESULT:
        on_result(p, m, now);
        break;
    default:
        break;
    }
}

/*
 * 박 b의 레인 색. cur는 가장 가까운 박(beat_nearest).
 * 내 턴: 고정 던지기 박(0, 2, 4, 6박)만 미리 노랑으로 깐다 (노랑은 내가 칠 박에만). 상대 턴은 INCOMING을 받아야 INCOMING 색.
 * 이미 지난 박은 던진 박(방금 던진 박은 색이 안 바뀌게)과 INCOMING·카운터 박만 색을 두고,
 * 던지지 않은 박과 오지 않은 펀치의 박은 보통 박으로 돌아간다.
 */
static BoxingLaneKind lane_kind(const BoxingPlay *p, int b, int cur) {
    if (p->end_beat > 0 && b >= p->end_beat)
        return BOXING_LANE_NONE;
    if (b < (p->first_beat > BOXING_INTRO_BEATS ? p->first_beat : BOXING_INTRO_BEATS)) /* 시작·재개 카운트다운 */
        return BOXING_LANE_INTRO;
    for (int i = 0; i < BOXING_PLAY_INCOMING_MAX; i++)
        if (p->incoming[i].land_beat == b && !p->incoming[i].early)
            return BOXING_LANE_INCOMING;
    if (b == p->counter_beat)
        return BOXING_LANE_COUNTER;
    if (b == p->last_throw_beat)
        return BOXING_LANE_THROW;
    if (b < cur)
        return BOXING_LANE_IDLE;
    return boxing_attacker(b, p->first_attacker) == p->my_side && boxing_can_throw(b, p->last_throw_beat)
        ? BOXING_LANE_THROW : BOXING_LANE_IDLE;
}

/* 가장 먼저 도착할, 아직 도착 전인 들어오는 펀치 */
static const BoxingIncoming *next_incoming(const BoxingPlay *p, long long now) {
    const BoxingIncoming *best = NULL;
    for (int i = 0; i < BOXING_PLAY_INCOMING_MAX; i++) {
        const BoxingIncoming *in = &p->incoming[i];
        if (in->land_beat == BOXING_NO_BEAT || in->early || beat_time(&p->beat, in->land_beat) <= now)
            continue;
        if (!best || in->land_beat < best->land_beat)
            best = in;
    }
    return best;
}

/* 도착 박을 막 지나 다 뻗은 채인 상대 펀치 (FOLLOW_MS 동안) */
static const BoxingIncoming *landed_incoming(const BoxingPlay *p, long long now) {
    for (int i = 0; i < BOXING_PLAY_INCOMING_MAX; i++) {
        const BoxingIncoming *in = &p->incoming[i];
        if (in->land_beat == BOXING_NO_BEAT || in->early)
            continue;
        long long t = beat_time(&p->beat, in->land_beat);
        if (now >= t && now < t + FOLLOW_MS)
            return in;
    }
    return NULL;
}

/*
 * 내가 던진 펀치: 누르자마자 그 손을 뒤로 당기고(예고), 도착 박 JAB_SNAP_MS 전부터 한 번에 뻗어
 * 도착 박에 다 뻗고, 도착 뒤 JAB_HOLD_MS 동안 뻗은 채 (플레이 테스트, 2026-11-27).
 */
static void my_punch_pose(const BoxingPlay *p, long long now, BoxingScene *s) {
    const BoxingMyPunch *best = NULL;
    for (int i = 0; i < BOXING_PLAY_INCOMING_MAX; i++) {
        const BoxingMyPunch *m = &p->my_punch[i];
        if (m->land_beat == BOXING_NO_BEAT || now > beat_time(&p->beat, m->land_beat) + JAB_HOLD_MS)
            continue;
        if (!best || m->land_beat < best->land_beat)
            best = m;
    }
    if (!best)
        return;
    long long land = beat_time(&p->beat, best->land_beat);
    s->me_dir = best->hand == BOXING_ACT_JAB_L ? -1 : 1;
    if (now < land - JAB_SNAP_MS) {
        s->me_pose = BOXING_ME_WINDUP;
        return;
    }
    s->me_pose = BOXING_ME_JAB;
    s->me_progress = now >= land ? 100 : (int)(100 - (land - now) * 100 / JAB_SNAP_MS);
}

static const char *banner_of(const BoxingPlay *p, int fb) {
    static const char *const count[] = { "3", "2", "1", "FIGHT" };
    if (p->winner)
        return p->winner == p->my_side ? "WIN" : "LOSE";
    if (fb < 0)
        return p->sudden_death ? "SUDDEN" : "READY";
    if (fb < BOXING_INTRO_BEATS)
        return count[fb];
    return NULL;
}

/* 지금 상태를 화면 장면으로 */
void boxing_play_scene(const BoxingPlay *p, long long now, BoxingScene *s) {
    int me = idx(p->my_side), opp = idx(-p->my_side);
    memset(s, 0, sizeof(*s));
    s->my_side = p->my_side;
    s->round = p->round;
    s->my_hp = p->hp[me];
    s->my_mp = p->mp[me];
    s->opp_hp = p->hp[opp];
    s->opp_mp = p->mp[opp];
    s->judge = -1;
    if (now < p->eng_until)
        s->notice = "ENG KEYS";
    if (!p->started) {
        s->banner = "READY";
        return;
    }

    int fb = beat_floor(&p->beat, now);
    /* 공격·수비 글자는 턴이 바뀐 직후에만 */
    if (!p->winner && fb >= BOXING_INTRO_BEATS && (p->end_beat == 0 || fb < p->end_beat)
        && boxing_bar_beat(fb) < ROLE_SHOW_BEATS)
        s->role = boxing_attacker(fb, p->first_attacker) == p->my_side ? 1 : -1;
    s->banner = banner_of(p, fb);

    /* 상대: 방금 도착한 펀치(다 뻗은 채), 날아오는 펀치(예고·펀치), 내 펀치에 대한 반응 순서 */
    const BoxingIncoming *landed = landed_incoming(p, now);
    const BoxingIncoming *in = next_incoming(p, now);
    if (landed) {
        s->opp_pose = BOXING_OPP_PUNCH;
        s->opp_dir = screen_dir_of_hand(landed->hand);
        s->opp_progress = 100;
    } else if (in) {
        long long left = beat_time(&p->beat, in->land_beat) - now;
        s->opp_dir = screen_dir_of_hand(in->hand);
        if (left <= PUNCH_MS) {
            s->opp_pose = BOXING_OPP_PUNCH;
            s->opp_progress = (int)(100 - left * 100 / PUNCH_MS);
        } else {
            s->opp_pose = BOXING_OPP_WINDUP;
        }
    } else if (now < p->opp_until) {
        s->opp_pose = p->opp_pose;
        s->opp_dir = p->opp_dir;
    }

    /* 나: 키로 한 동작(회피·가드·카운터·헛손질)이 먼저, 아니면 날아가는 내 펀치 */
    if (now < p->me_until) {
        s->me_pose = p->me_pose;
        s->me_dir = p->me_dir;
        s->me_progress = 100;
    } else {
        my_punch_pose(p, now, s);
    }
    if (p->winner) {
        s->ko = p->winner == p->my_side ? 1 : -1;
        s->ko_progress = (int)((now - p->ko_at) * 100 / KO_MS);
        if (s->ko_progress > 100)
            s->ko_progress = 100;
        if (s->ko < 0)
            s->hurt = 1;
    }
    s->opp_flash = now < p->opp_flash_until;
    if (now < p->whoosh_until)
        s->whoosh_dir = p->whoosh_dir;
    s->spark = now < p->spark_until;
    if (now < p->hurt_until) {
        s->hurt = 1;
        s->shake = (now / SHAKE_FRAME_MS) % 2 ? 1 : -1;
    }
    if (now < p->judge_until)
        s->judge = p->judge;
    s->counter_chance = p->counter_beat != BOXING_NO_BEAT;

    s->beat = &p->beat;
    s->now_ms = now;
    s->lane_first = beat_nearest(&p->beat, now, NULL) - 1;
    for (int i = 0; i < BOXING_VIEW_LANE; i++)
        s->lane[i] = lane_kind(p, s->lane_first + i, s->lane_first + 1);
}

/* 소리 이벤트 하나를 꺼낸다 (먼저 난 것부터). 없으면 0 */
int boxing_play_take_sound(BoxingPlay *p, BoxingSound *out) {
    if (p->sound_count == 0)
        return 0;
    *out = p->sounds[0];
    p->sound_count--;
    memmove(p->sounds, p->sounds + 1, sizeof(p->sounds[0]) * (size_t)p->sound_count);
    return 1;
}
