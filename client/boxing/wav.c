#include "wav.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset_file.h"

#define HEADER_SIZE 44   /* RIFF 12 + fmt 청크 24 + data 청크 머리 8 */
#define FORMAT_PCM 1

/* 리틀 엔디언을 바이트 단위로 읽는다 (CPU 바이트 순서와 상관없음) */
static unsigned read_u16(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static uint32_t read_u32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/*
 * 메모리의 WAV 파일을 해석해 샘플을 새로 할당한 버퍼에 담는다.
 * 표준 44바이트 헤더(RIFF, 크기 16의 fmt, data가 차례로)만 받는다.
 * 마지막 프레임이 덜 차 있으면 버리고, data 뒤의 나머지 바이트는 무시한다.
 * 성공 0 (out->samples는 wav_free로 해제), 실패 -1 (out은 비어 있다).
 */
int wav_parse(WavSound *out, const unsigned char *buf, size_t len) {
    memset(out, 0, sizeof(*out));
    if (len < HEADER_SIZE || memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0 ||
        memcmp(buf + 12, "fmt ", 4) != 0 || read_u32(buf + 16) != 16 ||
        memcmp(buf + 36, "data", 4) != 0)
        return -1;

    unsigned ch = read_u16(buf + 22);
    if (read_u16(buf + 20) != FORMAT_PCM || (ch != 1 && ch != 2) ||
        read_u32(buf + 24) != WAV_RATE || read_u16(buf + 32) != ch * 2 ||
        read_u16(buf + 34) != 16)
        return -1;

    int channels = (int)ch;
    uint32_t data_size = read_u32(buf + 40);
    if (data_size > len - HEADER_SIZE)
        return -1; /* 잘린 파일 */
    const unsigned char *data = buf + HEADER_SIZE;

    size_t frames = data_size / ((size_t)channels * 2);
    if (frames == 0)
        return -1;
    size_t count = frames * (size_t)channels;
    int16_t *samples = malloc(count * sizeof(int16_t));
    if (!samples)
        return -1;
    for (size_t i = 0; i < count; i++) {
        long v = (long)read_u16(data + 2 * i);
        if (v >= 32768)
            v -= 65536; /* 2의 보수 */
        samples[i] = (int16_t)v;
    }

    out->channels = channels;
    out->rate = WAV_RATE;
    out->frames = (long)frames;
    out->samples = samples;
    return 0;
}

/*
 * 파일을 open/fstat/read/close로 통째로 읽어 해석한다. 성공 0, 실패 -1.
 * 실패하면 err에 "경로: ..." 한 줄을 넣는다.
 */
int wav_load(WavSound *out, const char *path, char *err, size_t errlen) {
    size_t len;
    char *buf = asset_read(path, &len, err, errlen);
    int rc;

    memset(out, 0, sizeof(*out));
    if (!buf)
        return -1;
    rc = wav_parse(out, (const unsigned char *)buf, len);
    free(buf);
    if (rc != 0)
        snprintf(err, errlen, "%s: 소리 파일 형식이 올바르지 않습니다", path);
    return rc;
}

/* 샘플 버퍼 해제. 여러 번 불러도 된다 */
void wav_free(WavSound *w) {
    free(w->samples);
    memset(w, 0, sizeof(*w));
}
