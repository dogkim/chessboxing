#include "beat.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define MS_PER_MINUTE 60000LL

/* b > 0일 때 a / b를 내림 (C의 /는 0 쪽으로 버린다) */
static long long floor_div(long long a, long long b) {
    long long q = a / b;
    if (a % b != 0 && a < 0)
        q--;
    return q;
}

/* CLOCK_MONOTONIC 시각(ms). 실패하면 -1 */
long long beat_now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return -1;
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void beat_start(Beat *b, int bpm, long long t0_ms) {
    b->t0_ms = t0_ms;
    b->bpm = bpm;
}

/* 그 박의 시각(ms). 박 길이가 정수 ms가 아니어도 누적 오차 없이 내림한다 */
long long beat_time(const Beat *b, int beat) {
    return b->t0_ms + floor_div((long long)beat * MS_PER_MINUTE, b->bpm);
}

/*
 * t_ms에 가장 가까운 박 번호. offset_ms에 (t_ms − 그 박 시각)을 넣는다 (음수 = 일찍 누름).
 * 정확히 두 박 가운데면 뒤 박. t0 이전이면 음수 박이 나온다.
 */
int beat_nearest(const Beat *b, long long t_ms, int *offset_ms) {
    long long scaled = (t_ms - b->t0_ms) * b->bpm;
    int beat = (int)floor_div(scaled + MS_PER_MINUTE / 2, MS_PER_MINUTE);
    if (offset_ms)
        *offset_ms = (int)(t_ms - beat_time(b, beat));
    return beat;
}

/*
 * t_ms가 속한 박: beat_time(박) ≤ t_ms인 가장 큰 박 번호 (t0 이전이면 음수).
 * 화면에서 "지금 몇째 박인가"(준비 카운트, 공격·수비 표시)에 쓴다. 판정은 beat_nearest를 쓴다.
 */
int beat_floor(const Beat *b, long long t_ms) {
    int beat = (int)floor_div((t_ms - b->t0_ms) * b->bpm, MS_PER_MINUTE);
    if (beat_time(b, beat + 1) <= t_ms)
        beat++; /* beat_time은 ms를 내림하므로 1ms 안쪽 차이를 맞춘다 */
    return beat;
}

/* 박과의 차이 → 판정. window_percent(boxing_window_percent)만큼 Perfect·Good 범위를 줄인다 */
BoxingJudge beat_judge(int offset_ms, int window_percent) {
    int perfect = BOXING_PERFECT_MS * window_percent / 100;
    int good = BOXING_GOOD_MS * window_percent / 100;
    int d = abs(offset_ms);
    if (d <= perfect)
        return BOXING_PERFECT;
    if (d <= good)
        return BOXING_GOOD;
    return BOXING_MISS;
}
