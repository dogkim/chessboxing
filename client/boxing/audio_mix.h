#ifndef AUDIO_MIX_H
#define AUDIO_MIX_H

#include <stdint.h>

#include "wav.h"

/*
 * 소리 섞기 (순수 계산, ALSA·스레드 없음, 테스트 가능).
 * 오디오 스레드만 이 상태를 가진다. 출력은 스테레오 16비트 44100Hz 인터리브(L R L R …).
 */

#define AUDIO_MIX_RATE WAV_RATE
#define AUDIO_MIX_CHANNELS 2
#define AUDIO_MIX_VOICES 8          /* 동시에 나는 효과음 */
#define AUDIO_MIX_MUSIC_PERCENT 70  /* 음악 크기 (제안값, 효과음이 묻히지 않게) */
#define AUDIO_MIX_SFX_PERCENT 100   /* 효과음 크기 (제안값) */

typedef struct {
    const WavSound *sound; /* NULL이면 빈 칸 */
    long pos;
} AudioVoice;

typedef struct {
    const WavSound *music; /* 지금 곡, NULL이면 무음 */
    long pos;              /* 다음에 쓸 곡 안 프레임. 음수면 그만큼 무음 뒤 곡 처음 */
    AudioVoice voices[AUDIO_MIX_VOICES]; /* 효과음 (한 번 나고 끝) */
} AudioMix;

void audio_mix_init(AudioMix *m);
void audio_mix_set_music(AudioMix *m, const WavSound *music, long start_frame);
void audio_mix_play_sfx(AudioMix *m, const WavSound *sound);
void audio_mix_fill(AudioMix *m, int16_t *out, int frames);
long audio_mix_start_frame(long long heard_ms, long long t0_ms);

#endif
