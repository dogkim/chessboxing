#ifndef RENDER_MODULE_H
#define RENDER_MODULE_H

#include <stdint.h>

/*
 * 터미널 100x30칸을 100x60 픽셀 도트 화면으로 쓰는 렌더러.
 * 그리기 함수는 메모리 캔버스에만 그리고, render_present()가 화면에 내보낸다.
 * 모든 함수는 메인 스레드에서만 부른다.
 */

#define RENDER_W 100
#define RENDER_H 60

typedef uint8_t RenderColor; /* xterm 256색 번호 */

typedef struct {
    int w, h;
    const char *const *rows; /* 공백과 '.'은 투명 */
} RenderSprite;

typedef enum {
    RENDER_EVENT_NONE,
    RENDER_EVENT_KEY,
    RENDER_EVENT_MOUSE,   /* 왼쪽 버튼 클릭 */
    RENDER_EVENT_HOVER    /* 버튼을 누르지 않고 마우스를 움직임 (메뉴 버튼을 노랗게) */
} RenderEventType;

typedef struct {
    RenderEventType type;
    int key;     /* 키 값 (ncurses KEY_* 포함) */
    int x, y;    /* 마우스 위치, 캔버스 픽셀 좌표 */
} RenderEvent;

int render_init(void);
void render_shutdown(void);

void render_clear(RenderColor c);
void render_pixel(int x, int y, RenderColor c);
void render_rect(int x, int y, int w, int h, RenderColor c);
void render_frame(int x, int y, int w, int h, RenderColor c);
void render_sprite(const RenderSprite *s, int x, int y, RenderColor c);
void render_text(const char *s, int x, int y, RenderColor c, int scale);
int render_text_width(const char *s, int scale);
void render_blur_rect(int x, int y, int w, int h);

void render_present(void);
int render_poll(RenderEvent *ev, int timeout_ms);

#endif
