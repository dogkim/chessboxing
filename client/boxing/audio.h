#ifndef AUDIO_H
#define AUDIO_H

/*
 * 소리 출력 (ALSA, 별도 스레드). 메인 스레드는 잠금 안에서 명령만 남기고,
 * 오디오 스레드가 섞어서(audio_mix) PCM에 쓴다. 오디오 스레드는 ncurses를 부르지 않는다.
 * 소리 장치가 없거나 파일이 없으면 경고 한 줄을 남기고 무음으로 계속한다 (다른 audio_ 함수는 아무것도 안 함).
 * 곡은 체스 1곡, 복싱 1곡이 audio.c에 고정돼 있다.
 * 환경 변수 CHESSBOXING_AUDIO: "off"면 소리를 켜지 않고, 그 밖의 값은 ALSA 장치 이름 (기본 "default").
 */

#define AUDIO_LATENCY_US 40000   /* ALSA 버퍼 지연 (제안값) */
#define AUDIO_PERIOD_FRAMES 441  /* 한 번에 섞어 쓰는 프레임 (10ms) */
#define AUDIO_DEVICE_ENV "CHESSBOXING_AUDIO"
#define AUDIO_SFX_QUEUE 16       /* 오디오 스레드가 가져가기 전에 쌓이는 효과음 */
#define AUDIO_OFFSET_STEP 10     /* [ ] 키 한 번 (ms) */
#define AUDIO_OFFSET_MAX 300     /* 지연 보정 범위 ±ms */

/* 곡 종류. 체스 곡은 처음부터, 복싱 곡은 0박을 t0_ms에 맞춰 튼다 */
typedef enum { MUSIC_CHESS, MUSIC_BOXING, MUSIC_COUNT } MusicKind;

/* 효과음 (assets/sfx/의 파일, 순서는 audio.c의 이름 표와 같다) */
typedef enum {
    AUDIO_SFX_BELL,    /* bell.wav */
    AUDIO_SFX_READY,   /* count.wav */
    AUDIO_SFX_PUNCH,   /* punch.wav */
    AUDIO_SFX_GUARD,   /* guard.wav */
    AUDIO_SFX_WHOOSH,  /* whoosh.wav */
    AUDIO_SFX_PERFECT, /* perfect.wav */
    AUDIO_SFX_GOOD,    /* good.wav */
    AUDIO_SFX_MISS,    /* miss.wav */
    AUDIO_SFX_COUNTER, /* counter.wav */
    AUDIO_SFX_MAX
} AudioSfx;

typedef struct {
    int ready;     /* 소리가 켜져 있음 */
    int failed;    /* 오디오 스레드가 쓰기에 실패해 멈춤 */
    int offset_ms; /* 지연 보정: 장치가 snd_pcm_delay보다 이만큼 늦게 소리를 낸다고 본다 */
} AudioStatus;

int audio_init(const char *asset_dir);
void audio_shutdown(void);
void audio_play_music(MusicKind kind, long long t0_ms);
void audio_stop_music(void);
void audio_sfx(AudioSfx id);
void audio_adjust_offset(int delta_ms);
void audio_get_status(AudioStatus *out);

#endif
