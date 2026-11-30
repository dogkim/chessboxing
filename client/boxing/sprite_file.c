#include "sprite_file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset_file.h"

/* "side", "shadow", 또는 256색 번호 */
static SpriteColorRef color_ref(const char *s) {
    SpriteColorRef ref = { SPRITE_FIXED, (RenderColor)atoi(s) };
    if (strcmp(s, "side") == 0)
        ref.kind = SPRITE_SIDE;
    else if (strcmp(s, "shadow") == 0)
        ref.kind = SPRITE_SHADOW;
    return ref;
}

/* 글자의 픽셀 값 (1부터). 팔레트에 없는 글자('.', 공백)는 0 = 투명 */
static unsigned char pixel_of(const SpriteImage *img, char ch) {
    for (int i = 0; i < img->ncolors; i++)
        if (img->colors[i].ch == ch)
            return (unsigned char)(i + 1);
    return 0;
}

/*
 * 스프라이트 텍스트를 해석한다: size, pal 줄들, rows, 그림 h줄. 나머지 줄(주석 등)은 건너뛴다.
 * 성공 0, size가 범위를 벗어나거나 그림 줄이 모자라면 -1.
 */
int sprite_parse(SpriteImage *img, const char *text, size_t len) {
    char line[256], ch, normal[16], hurt[16];
    int n, y = -1; /* y: 다음 그림 줄. -1이면 아직 rows 전 */
    FILE *f = fmemopen((void *)text, len, "r");

    memset(img, 0, sizeof(*img));
    if (!f)
        return -1;
    while (y < img->h && fgets(line, sizeof(line), f)) {
        if (y >= 0) {
            n = (int)strcspn(line, "\r\n");
            for (int x = 0; x < n && x < img->w; x++)
                img->px[y][x] = pixel_of(img, line[x]);
            y++;
        } else if (sscanf(line, " size %d %d", &img->w, &img->h) == 2) {
            if (img->w < 1 || img->w > SPRITE_MAX_W || img->h < 1 || img->h > SPRITE_MAX_H) {
                img->h = 0;
                break;
            }
        } else if (img->ncolors < SPRITE_MAX_COLORS &&
                   (n = sscanf(line, " pal %c %15s %15s", &ch, normal, hurt)) >= 2) {
            /* 맞은색을 안 쓰면 보통 색과 같다 */
            img->colors[img->ncolors++] =
                (SpriteColor){ ch, color_ref(normal), color_ref(n == 3 ? hurt : normal) };
        } else if (sscanf(line, " %15s", normal) == 1 && strcmp(normal, "rows") == 0) {
            y = 0;
        }
    }
    fclose(f);
    return img->h > 0 && y == img->h ? 0 : -1;
}

/* 파일을 읽어 해석한다. 성공 0, 실패 -1 (err에 "경로: ..." 한 줄) */
int sprite_load(SpriteImage *img, const char *path, char *err, size_t errlen) {
    size_t len;
    char *text = asset_read(path, &len, err, errlen);
    int rc;

    if (!text)
        return -1;
    rc = sprite_parse(img, text, len);
    free(text);
    if (rc != 0)
        snprintf(err, errlen, "%s: 스프라이트 형식이 올바르지 않습니다", path);
    return rc;
}

/*
 * 픽셀 값(px의 1~ncolors) → 256색 번호. side·shadow는 그릴 때 넘기는 편 색.
 * hurt가 1이면 맞은색. 0(투명)이나 범위 밖이면 0 (호출하는 쪽이 0을 건너뛴다).
 */
RenderColor sprite_color(const SpriteImage *img, int value,
                         RenderColor side, RenderColor shadow, int hurt) {
    if (value < 1 || value > img->ncolors)
        return 0;
    const SpriteColor *c = &img->colors[value - 1];
    const SpriteColorRef *ref = hurt ? &c->hurt : &c->normal;
    return ref->kind == SPRITE_SIDE ? side : ref->kind == SPRITE_SHADOW ? shadow : ref->color;
}
