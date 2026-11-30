#ifndef BEAT_H
#define BEAT_H

#include "boxing_rules.h"

/*
 * 박 시계. 0박 시각 t0(로컬 CLOCK_MONOTONIC ms)과 BPM으로 박 번호와 판정을 계산한다.
 * beat_now_ms()만 시계를 읽고, 나머지는 시각을 인자로 받는다 (테스트 가능).
 */

typedef struct {
    long long t0_ms; /* 0박 시각 */
    int bpm;
} Beat;

long long beat_now_ms(void);
void beat_start(Beat *b, int bpm, long long t0_ms);
long long beat_time(const Beat *b, int beat);
int beat_nearest(const Beat *b, long long t_ms, int *offset_ms);
int beat_floor(const Beat *b, long long t_ms);
BoxingJudge beat_judge(int offset_ms, int window_percent);

#endif
