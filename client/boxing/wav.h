#ifndef WAV_H
#define WAV_H

#include <stddef.h>
#include <stdint.h>

/*
 * WAV 파일 읽기와 해석. ALSA를 모른다 (테스트 가능).
 * 받는 형식: 표준 44바이트 헤더의 RIFF/WAVE, PCM, 16비트, 44100Hz, 모노·스테레오.
 */

#define WAV_RATE 44100

typedef struct {
    int channels;     /* 1 또는 2 */
    int rate;         /* WAV_RATE */
    long frames;      /* 프레임 수 (채널마다 샘플 하나) */
    int16_t *samples; /* frames × channels개. 스테레오는 L R L R … 순서. wav_free()로 해제 */
} WavSound;

int wav_parse(WavSound *out, const unsigned char *buf, size_t len);
int wav_load(WavSound *out, const char *path, char *err, size_t errlen);
void wav_free(WavSound *w);

#endif
