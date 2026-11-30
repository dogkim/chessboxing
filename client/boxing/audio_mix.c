#include "audio_mix.h"

#include <string.h>

void audio_mix_init(AudioMix *m) {
    memset(m, 0, sizeof(*m));
}

/*
 * 곡을 바로 바꾼다 (music이 NULL이면 멈춤). start_frame이 음수면 그만큼 무음을 쓴 뒤 곡 처음부터,
 * 곡 길이보다 크면 반복한 자리부터 (곡은 끝나면 처음으로 돈다).
 */
void audio_mix_set_music(AudioMix *m, const WavSound *music, long start_frame) {
    m->music = music;
    m->pos = start_frame;
    if (music && music->frames > 0 && start_frame > 0)
        m->pos = start_frame % music->frames;
}

/*
 * 효과음 하나를 처음부터 낸다. 빈 칸이 없으면 가장 오래 난(위치가 가장 큰) 소리를 끊고 그 칸에.
 */
void audio_mix_play_sfx(AudioMix *m, const WavSound *sound) {
    if (!sound || sound->frames <= 0)
        return;
    AudioVoice *slot = &m->voices[0];
    for (int i = 0; i < AUDIO_MIX_VOICES; i++) {
        if (!m->voices[i].sound) {
            slot = &m->voices[i];
            break;
        }
        if (m->voices[i].pos > slot->pos)
            slot = &m->voices[i];
    }
    slot->sound = sound;
    slot->pos = 0;
}

/* 소리 하나의 지금 프레임 (모노는 양쪽 같은 값) */
static void sample_at(const WavSound *w, long pos, long *l, long *r) {
    const int16_t *s = w->samples + pos * w->channels;
    *l = s[0];
    *r = w->channels == 2 ? s[1] : s[0];
}

static int16_t clip16(long v) {
    if (v > 32767)
        return 32767;
    if (v < -32768)
        return -32768;
    return (int16_t)v;
}

/*
 * frames개 프레임(스테레오)을 out에 쓴다.
 * 음악 × 70% + 효과음들 × 100%를 long으로 더한 뒤 int16 범위로 자른다.
 * 끝난 효과음 칸은 비운다.
 */
void audio_mix_fill(AudioMix *m, int16_t *out, int frames) {
    const WavSound *w = m->music;
    for (int i = 0; i < frames; i++) {
        long l = 0, r = 0, sl, sr;
        if (w && w->frames > 0) {
            if (m->pos >= 0) {
                sample_at(w, m->pos, &sl, &sr);
                l += sl * AUDIO_MIX_MUSIC_PERCENT / 100;
                r += sr * AUDIO_MIX_MUSIC_PERCENT / 100;
            }
            m->pos++;
            if (m->pos >= w->frames)
                m->pos = 0;
        }
        for (int k = 0; k < AUDIO_MIX_VOICES; k++) {
            AudioVoice *v = &m->voices[k];
            if (!v->sound)
                continue;
            sample_at(v->sound, v->pos, &sl, &sr);
            l += sl * AUDIO_MIX_SFX_PERCENT / 100;
            r += sr * AUDIO_MIX_SFX_PERCENT / 100;
            if (++v->pos >= v->sound->frames)
                v->sound = NULL; /* 끝난 효과음 */
        }
        out[2 * i] = clip16(l);
        out[2 * i + 1] = clip16(r);
    }
}

/*
 * 들리는 시각 heard_ms에 곡의 몇째 프레임이 나와야 0박(t0_ms)이 맞는지.
 * heard < t0이면 음수 (그만큼 무음 뒤 시작).
 */
long audio_mix_start_frame(long long heard_ms, long long t0_ms) {
    return (long)((heard_ms - t0_ms) * AUDIO_MIX_RATE / 1000);
}
