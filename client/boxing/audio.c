#include "audio.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_mix.h"
#include "beat.h"
#include "wav.h"

/* 음악 명령 (메인 스레드가 쓰고 오디오 스레드가 가져간다) */
typedef struct {
    int pending;       /* 새 명령이 있다 */
    int kind;          /* MusicKind, -1이면 멈춤 */
    long long t0_ms;   /* 복싱 곡의 0박 시각 */
} MusicCmd;

/*
 * 잠금은 하나뿐이다 (state_lock). 명령을 주고받을 때만 잡고, PCM에 쓰는 동안은 잡지 않는다.
 * 나중에 다른 잠금이 생기면 이 잠금을 항상 마지막(가장 안쪽)에 잡는다.
 */
static pthread_mutex_t state_lock = PTHREAD_MUTEX_INITIALIZER;
static int running;                     /* state_lock */
static MusicCmd cmd;                    /* state_lock */
static int failed;                      /* state_lock: 스레드가 쓰기에 실패해 멈췄다 */
static int sfx_queue[AUDIO_SFX_QUEUE];  /* state_lock: 낼 효과음 */
static int sfx_count;                   /* state_lock */
static int offset_ms;                   /* state_lock: 지연 보정 */

/* 메인 스레드만 쓴다 */
static int ready;
static pthread_t thread;
static int playing_kind = -1; /* 지금 트는 곡 종류 (-1 없음) */
static long long playing_t0;

/* 스레드를 만들기 전에 다 정하고 그 뒤로 바꾸지 않는다 (오디오 스레드가 잠금 없이 읽는다) */
static snd_pcm_t *pcm;
static WavSound music[MUSIC_COUNT];
static WavSound sfx[AUDIO_SFX_MAX];

/* 곡은 종류마다 하나씩 고정 (assets/music/) */
static const char *const music_files[MUSIC_COUNT] = {
    "chess_calm.wav", "box_jab.wav",
};

static const char *const sfx_files[AUDIO_SFX_MAX] = {
    "bell", "count", "punch", "guard", "whoosh", "perfect", "good", "miss", "counter",
};

static void lock_state(void) {
    pthread_mutex_lock(&state_lock);
}

static void unlock_state(void) {
    pthread_mutex_unlock(&state_lock);
}

static void free_sounds(void) {
    for (int i = 0; i < MUSIC_COUNT; i++)
        wav_free(&music[i]);
    for (int i = 0; i < AUDIO_SFX_MAX; i++)
        wav_free(&sfx[i]);
}

/*
 * 버퍼를 끝까지 쓴다. 언더런(-EPIPE)·장치 일시 정지(-ESTRPIPE)·EINTR은 snd_pcm_recover로 복구.
 * 성공 0, 복구 실패 -1.
 */
static int write_all(const int16_t *buf, int frames) {
    while (frames > 0) {
        snd_pcm_sframes_t n = snd_pcm_writei(pcm, buf, (snd_pcm_uframes_t)frames);
        if (n < 0) {
            if (snd_pcm_recover(pcm, (int)n, 1) < 0)
                return -1;
            continue;
        }
        buf += n * AUDIO_MIX_CHANNELS;
        frames -= (int)n;
    }
    return 0;
}

/*
 * 지금 쓰려는 프레임이 들리는 시각(지금 + 버퍼에 남은 프레임 + 지연 보정)에
 * 곡의 어느 프레임이 나와야 0박이 t0에 들리는지 (음수면 그만큼 무음).
 */
static long expected_frame(long long t0_ms, int offset) {
    snd_pcm_sframes_t delay = 0;
    if (snd_pcm_delay(pcm, &delay) < 0 || delay < 0)
        delay = 0;
    long long heard = beat_now_ms() + (long long)delay * 1000 / AUDIO_MIX_RATE + offset;
    return audio_mix_start_frame(heard, t0_ms);
}

/*
 * 곡 바꾸기. 체스 곡은 처음부터. 복싱 곡은 0박이 t0에 들리는 자리부터:
 * 0박 전이면 무음 뒤 그대로 (첫 킥이 또렷하게), 이미 지났으면 그 자리부터.
 */
static void start_music(AudioMix *mix, const MusicCmd *c, int offset) {
    if (c->kind < 0 || music[c->kind].frames == 0) {
        audio_mix_set_music(mix, NULL, 0);
        return;
    }
    long start = c->kind == MUSIC_BOXING ? expected_frame(c->t0_ms, offset) : 0;
    audio_mix_set_music(mix, &music[c->kind], start);
}

/*
 * 오디오 스레드: 명령·효과음 가져오기 → 섞기 → 쓰기 (쓰기가 막히며 속도를 맞춘다).
 * running이 0이 되면 바로 끝난다.
 */
static void *audio_thread(void *arg) {
    static int16_t buf[AUDIO_PERIOD_FRAMES * AUDIO_MIX_CHANNELS];
    int new_sfx[AUDIO_SFX_QUEUE];
    AudioMix mix;
    (void)arg;
    audio_mix_init(&mix);
    for (;;) {
        lock_state();
        int run = running;
        MusicCmd c = cmd;
        cmd.pending = 0;
        int offset = offset_ms;
        int n_sfx = sfx_count;
        memcpy(new_sfx, sfx_queue, sizeof(new_sfx[0]) * (size_t)n_sfx);
        sfx_count = 0;
        unlock_state();
        if (!run)
            break;
        if (c.pending)
            start_music(&mix, &c, offset);
        for (int i = 0; i < n_sfx; i++)
            audio_mix_play_sfx(&mix, &sfx[new_sfx[i]]); /* 읽지 못한 효과음은 길이 0이라 무시된다 */
        audio_mix_fill(&mix, buf, AUDIO_PERIOD_FRAMES);
        if (write_all(buf, AUDIO_PERIOD_FRAMES) < 0) {
            lock_state();
            failed = 1; /* 화면을 쓰는 중이라 여기서 출력하지 않는다 */
            unlock_state();
            break;
        }
    }
    return NULL;
}

/* ALSA 라이브러리가 stderr에 찍는 글자가 화면을 덮지 않게 버린다 */
static void ignore_alsa_error(const char *file, int line, const char *func, int err, const char *fmt, ...) {
    (void)file;
    (void)line;
    (void)func;
    (void)err;
    (void)fmt;
}

static int open_pcm(const char *device) {
    snd_lib_error_set_handler(ignore_alsa_error);
    int rc = snd_pcm_open(&pcm, device, SND_PCM_STREAM_PLAYBACK, 0);
    if (rc < 0 && strcmp(device, "default") == 0) /* WSL처럼 사운드 카드 없이 PulseAudio만 있는 환경 */
        rc = snd_pcm_open(&pcm, "pulse", SND_PCM_STREAM_PLAYBACK, 0);
    if (rc < 0) {
        fprintf(stderr, "소리 장치 '%s'를 열 수 없습니다 (%s). 소리 없이 계속합니다\n", device, snd_strerror(rc));
        pcm = NULL;
        return -1;
    }
    rc = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                            AUDIO_MIX_CHANNELS, AUDIO_MIX_RATE, 1, AUDIO_LATENCY_US);
    if (rc < 0) {
        fprintf(stderr, "소리 장치 설정 실패 (%s). 소리 없이 계속합니다\n", snd_strerror(rc));
        snd_pcm_close(pcm);
        pcm = NULL;
        return -1;
    }
    return 0;
}

/* 시그널을 막은 채 스레드를 만든다: SIGINT·SIGTERM·SIGALRM·SIGPIPE가 메인 스레드로만 가게 */
static int start_thread(void) {
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGALRM);
    sigaddset(&block, SIGPIPE);
    int rc = pthread_sigmask(SIG_BLOCK, &block, &old);
    if (rc != 0) {
        errno = rc;
        perror("pthread_sigmask");
        return -1;
    }
    lock_state();
    running = 1;
    failed = 0;
    sfx_count = 0;
    memset(&cmd, 0, sizeof(cmd));
    unlock_state();
    rc = pthread_create(&thread, NULL, audio_thread, NULL);
    int restore = pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (restore != 0) {
        errno = restore;
        perror("pthread_sigmask");
    }
    if (rc != 0) {
        errno = rc;
        perror("pthread_create");
        lock_state();
        running = 0;
        unlock_state();
        return -1;
    }
    return 0;
}

/*
 * 곡과 효과음을 읽고, PCM을 열고, 오디오 스레드를 시작한다. stderr를 쓰므로 render_init() 전에 부른다.
 * 성공 0. 실패 -1이면 무음 (경고를 이미 찍었다).
 */
int audio_init(const char *asset_dir) {
    char path[512], err[256];
    const char *device = getenv(AUDIO_DEVICE_ENV);
    int n;
    if (ready)
        return 0;
    if (device && strcmp(device, "off") == 0)
        return -1;
    if (!device || !*device)
        device = "default";

    for (int i = 0; i < MUSIC_COUNT; i++) {
        n = snprintf(path, sizeof(path), "%s/music/%s", asset_dir, music_files[i]);
        if (n < 0 || (size_t)n >= sizeof(path))
            fprintf(stderr, "곡을 건너뜁니다: 경로가 너무 깁니다 (%s)\n", music_files[i]);
        else if (wav_load(&music[i], path, err, sizeof(err)) != 0)
            fprintf(stderr, "곡을 건너뜁니다: %s\n", err);
    }
    for (int i = 0; i < AUDIO_SFX_MAX; i++) {
        n = snprintf(path, sizeof(path), "%s/sfx/%s.wav", asset_dir, sfx_files[i]);
        if (n < 0 || (size_t)n >= sizeof(path))
            fprintf(stderr, "효과음을 건너뜁니다: 경로가 너무 깁니다 (%s)\n", sfx_files[i]);
        else if (wav_load(&sfx[i], path, err, sizeof(err)) != 0)
            fprintf(stderr, "효과음을 건너뜁니다: %s\n", err);
    }

    if (open_pcm(device) != 0) {
        free_sounds();
        return -1;
    }
    if (start_thread() != 0) {
        snd_pcm_close(pcm);
        pcm = NULL;
        free_sounds();
        return -1;
    }
    ready = 1;
    return 0;
}

/*
 * 스레드를 끝내고(join) PCM을 닫고 곡을 해제한다. 여러 번 불러도 된다.
 * 버퍼에 남은 끝부분(40ms 안)은 snd_pcm_drain으로 들려준다. 스레드가 쓰기에 실패해 멈췄으면 snd_pcm_drop.
 */
void audio_shutdown(void) {
    if (!ready)
        return;
    lock_state();
    running = 0;
    unlock_state();
    int rc = pthread_join(thread, NULL); /* 쓰기 하나(40ms 안) */
    if (rc != 0) {
        errno = rc;
        perror("pthread_join");
    }
    lock_state();
    int broken = failed;
    unlock_state();
    if (broken) {
        rc = snd_pcm_drop(pcm);
        if (rc < 0)
            fprintf(stderr, "snd_pcm_drop: %s\n", snd_strerror(rc));
    } else {
        rc = snd_pcm_drain(pcm);
        if (rc < 0)
            fprintf(stderr, "snd_pcm_drain: %s\n", snd_strerror(rc));
    }
    rc = snd_pcm_close(pcm);
    if (rc < 0)
        fprintf(stderr, "snd_pcm_close: %s\n", snd_strerror(rc));
    pcm = NULL;
    free_sounds();
    ready = 0;
    playing_kind = -1;
}

/* 그 종류의 곡을 오디오 스레드에 보낸다 (같은 곡이어도 다시) */
static void send_music(int kind, long long t0_ms) {
    playing_kind = kind;
    playing_t0 = t0_ms;
    lock_state();
    cmd.pending = 1;
    cmd.kind = kind;
    cmd.t0_ms = t0_ms;
    unlock_state();
}

/*
 * 그 종류의 곡을 튼다. 복싱 곡은 0박이 t0_ms에 들리게 맞추고, 체스 곡은 처음부터 (t0_ms는 쓰지 않는다).
 * 같은 곡(복싱은 같은 t0)을 이미 트는 중이면 아무것도 안 한다: 상태 메시지마다 불러도 처음부터 다시 틀지 않는다.
 */
void audio_play_music(MusicKind kind, long long t0_ms) {
    if (!ready)
        return;
    int k = kind == MUSIC_BOXING ? MUSIC_BOXING : MUSIC_CHESS;
    if (playing_kind == k && (k == MUSIC_CHESS || playing_t0 == t0_ms))
        return;
    send_music(k, t0_ms);
}

/* 음악을 멈춘다 (효과음은 계속) */
void audio_stop_music(void) {
    if (!ready)
        return;
    playing_kind = -1;
    lock_state();
    cmd.pending = 1;
    cmd.kind = -1;
    unlock_state();
}

/* 효과음 하나 (다음 주기, 최대 10ms 뒤에 난다). 큐가 차면 버린다 */
void audio_sfx(AudioSfx id) {
    if (!ready || (int)id < 0 || id >= AUDIO_SFX_MAX)
        return;
    lock_state();
    if (sfx_count < AUDIO_SFX_QUEUE)
        sfx_queue[sfx_count++] = (int)id;
    unlock_state();
}

/*
 * 지연 보정 바꾸기 (±AUDIO_OFFSET_MAX). 장치가 소리를 늦게 내면(킥이 박자 레인보다 늦게 들리면) 올린다.
 * 복싱 곡을 트는 중이면 바로 다시 맞춘다. 실행이 끝나면 잊는다.
 */
void audio_adjust_offset(int delta_ms) {
    if (!ready)
        return;
    lock_state();
    int v = offset_ms + delta_ms;
    offset_ms = v < -AUDIO_OFFSET_MAX ? -AUDIO_OFFSET_MAX : v > AUDIO_OFFSET_MAX ? AUDIO_OFFSET_MAX : v;
    unlock_state();
    if (playing_kind == MUSIC_BOXING)
        send_music(MUSIC_BOXING, playing_t0);
}

void audio_get_status(AudioStatus *out) {
    memset(out, 0, sizeof(*out));
    if (!ready)
        return;
    out->ready = 1;
    lock_state();
    out->failed = failed;
    out->offset_ms = offset_ms;
    unlock_state();
}
