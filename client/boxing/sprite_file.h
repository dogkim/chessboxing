#ifndef SPRITE_FILE_H
#define SPRITE_FILE_H

#include <stddef.h>

#include "render.h" /* RenderColor, RENDER_W, RENDER_H (타입·상수만, 렌더러 함수는 부르지 않는다) */

/*
 * 여러 색 스프라이트 텍스트 파일(assets/sprites/ 아래 .spr) 읽기와 해석.
 * 그리기는 하지 않는다 (복싱 화면이 render_pixel()로 찍는다).
 */

#define SPRITE_MAX_W RENDER_W
#define SPRITE_MAX_H RENDER_H
#define SPRITE_MAX_COLORS 16

typedef enum {
    SPRITE_FIXED,  /* 정해진 256색 번호 */
    SPRITE_SIDE,   /* 그릴 때 넘기는 편 색 */
    SPRITE_SHADOW  /* 그릴 때 넘기는 편 그림자 색 */
} SpriteColorKind;

typedef struct {
    SpriteColorKind kind;
    RenderColor color; /* SPRITE_FIXED일 때 색 번호 */
} SpriteColorRef;

typedef struct {
    char ch;               /* 그림에 쓰는 글자 */
    SpriteColorRef normal; /* 보통 */
    SpriteColorRef hurt;   /* 붉은 화면 (맞았을 때) */
} SpriteColor;

typedef struct {
    int w, h;
    int ncolors;
    SpriteColor colors[SPRITE_MAX_COLORS];
    unsigned char px[SPRITE_MAX_H][SPRITE_MAX_W]; /* 0 = 투명, k = colors[k - 1] */
} SpriteImage;

int sprite_parse(SpriteImage *img, const char *text, size_t len);
int sprite_load(SpriteImage *img, const char *path, char *err, size_t errlen);
RenderColor sprite_color(const SpriteImage *img, int value,
                         RenderColor side, RenderColor shadow, int hurt);

#endif
