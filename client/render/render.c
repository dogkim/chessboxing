#define NCURSES_WIDECHAR 1
#include "render.h"

#include <locale.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define CELL_ROWS (RENDER_H / 2)

static RenderColor canvas[RENDER_H][RENDER_W];
static int pair_of[256][256];
static int next_pair = 1;
static int started;

static const unsigned char cube_levels[6] = { 0, 95, 135, 175, 215, 255 };

/* 3x5 글꼴: 위에서 아래로 한 줄에 3비트 */
static const struct {
    char ch;
    unsigned char rows[5];
} font[] = {
    { 'A', { 2, 5, 7, 5, 5 } }, { 'B', { 6, 5, 6, 5, 6 } }, { 'C', { 3, 4, 4, 4, 3 } },
    { 'D', { 6, 5, 5, 5, 6 } }, { 'E', { 7, 4, 6, 4, 7 } }, { 'F', { 7, 4, 6, 4, 4 } },
    { 'G', { 3, 4, 5, 5, 3 } }, { 'H', { 5, 5, 7, 5, 5 } }, { 'I', { 7, 2, 2, 2, 7 } },
    { 'J', { 1, 1, 1, 5, 2 } }, { 'K', { 5, 5, 6, 5, 5 } }, { 'L', { 4, 4, 4, 4, 7 } },
    { 'M', { 5, 7, 7, 5, 5 } }, { 'N', { 6, 5, 5, 5, 5 } }, { 'O', { 2, 5, 5, 5, 2 } },
    { 'P', { 6, 5, 6, 4, 4 } }, { 'Q', { 2, 5, 5, 7, 3 } }, { 'R', { 6, 5, 6, 5, 5 } },
    { 'S', { 3, 4, 2, 1, 6 } }, { 'T', { 7, 2, 2, 2, 2 } }, { 'U', { 5, 5, 5, 5, 7 } },
    { 'V', { 5, 5, 5, 5, 2 } }, { 'W', { 5, 5, 7, 7, 5 } }, { 'X', { 5, 5, 2, 5, 5 } },
    { 'Y', { 5, 5, 2, 2, 2 } }, { 'Z', { 7, 1, 2, 4, 7 } }, { '0', { 7, 5, 5, 5, 7 } },
    { '1', { 2, 6, 2, 2, 7 } }, { '2', { 6, 1, 2, 4, 7 } }, { '3', { 6, 1, 2, 1, 6 } },
    { '4', { 5, 5, 7, 1, 1 } }, { '5', { 7, 4, 6, 1, 6 } }, { '6', { 3, 4, 7, 5, 7 } },
    { '7', { 7, 1, 2, 2, 2 } }, { '8', { 7, 5, 7, 5, 7 } }, { '9', { 7, 5, 7, 1, 6 } },
    { '+', { 0, 2, 7, 2, 0 } }, { '-', { 0, 0, 7, 0, 0 } }, { '!', { 2, 2, 2, 0, 2 } },
    { ':', { 0, 2, 0, 2, 0 } }, { '.', { 0, 0, 0, 0, 2 } }, { '/', { 1, 1, 2, 4, 4 } },
};

static void color_to_rgb(RenderColor c, int rgb[3]) {
    if (c >= 232) {
        rgb[0] = rgb[1] = rgb[2] = 8 + (c - 232) * 10;
    } else if (c >= 16) {
        int v = c - 16;
        rgb[0] = cube_levels[v / 36];
        rgb[1] = cube_levels[v / 6 % 6];
        rgb[2] = cube_levels[v % 6];
    } else {
        rgb[0] = rgb[1] = rgb[2] = c < 8 ? 0 : 128; /* 테마 색은 쓰지 않는다 */
    }
}

static int nearest_level(int v) {
    int best = 0;
    for (int i = 1; i < 6; i++)
        if (abs(cube_levels[i] - v) < abs(cube_levels[best] - v))
            best = i;
    return best;
}

static RenderColor rgb_to_color(const int rgb[3]) {
    int level[3], dist_cube = 0;
    for (int i = 0; i < 3; i++) {
        level[i] = nearest_level(rgb[i]);
        int d = rgb[i] - cube_levels[level[i]];
        dist_cube += d * d;
    }
    int gray = (rgb[0] + rgb[1] + rgb[2]) / 3;
    int index = (gray - 8 + 5) / 10;
    index = index < 0 ? 0 : index > 23 ? 23 : index;
    int gray_value = 8 + index * 10, dist_gray = 0;
    for (int i = 0; i < 3; i++)
        dist_gray += (rgb[i] - gray_value) * (rgb[i] - gray_value);
    if (dist_gray < dist_cube)
        return (RenderColor)(232 + index);
    return (RenderColor)(16 + 36 * level[0] + 6 * level[1] + level[2]);
}

int render_init(void) {
    if (!setlocale(LC_ALL, "") || !strstr(setlocale(LC_CTYPE, NULL), "UTF"))
        setlocale(LC_ALL, "C.UTF-8");
    if (!initscr())
        return -1;
    started = 1;
    if (!has_colors() || start_color() == ERR || COLORS < 256) {
        render_shutdown();
        fprintf(stderr, "256색을 지원하는 터미널이 필요합니다. (TERM=xterm-256color)\n");
        return -1;
    }
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    /* Esc가 방향키 같은 특수키의 시작인지 보려고 ncurses가 기다리는 시간. 기본 1초라 Esc가 느리게 반응했다 */
    set_escdelay(25);
    curs_set(0);
    /* 걸러진 마우스 신호(떼기, 오른쪽 버튼 등)가 오면 getch가 다음 입력까지 막혀서 모두 받는다 */
    mousemask(ALL_MOUSE_EVENTS | REPORT_MOUSE_POSITION, NULL);
    mouseinterval(0);
    /* 버튼을 누르지 않은 마우스 이동도 보내 달라고 터미널에 요청한다 (xterm 1003). 지원 안 하면 무시된다 */
    printf("\033[?1003h");
    fflush(stdout);
    render_clear(16);
    return 0;
}

void render_shutdown(void) {
    if (started) {
        printf("\033[?1003l");   /* 마우스 이동 보고 끄기 */
        fflush(stdout);
        endwin();
        started = 0;
    }
}

void render_clear(RenderColor c) {
    memset(canvas, c, sizeof(canvas));
}

void render_pixel(int x, int y, RenderColor c) {
    if (x >= 0 && x < RENDER_W && y >= 0 && y < RENDER_H)
        canvas[y][x] = c;
}

void render_rect(int x, int y, int w, int h, RenderColor c) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            render_pixel(x + i, y + j, c);
}

void render_frame(int x, int y, int w, int h, RenderColor c) {
    render_rect(x, y, w, 1, c);
    render_rect(x, y + h - 1, w, 1, c);
    render_rect(x, y, 1, h, c);
    render_rect(x + w - 1, y, 1, h, c);
}

void render_sprite(const RenderSprite *s, int x, int y, RenderColor c) {
    for (int j = 0; j < s->h; j++)
        for (int i = 0; i < s->w; i++)
            if (s->rows[j][i] != ' ' && s->rows[j][i] != '.')
                render_pixel(x + i, y + j, c);
}

static const unsigned char *find_glyph(char ch) {
    if (ch >= 'a' && ch <= 'z')
        ch = (char)(ch - 'a' + 'A');
    for (size_t i = 0; i < sizeof(font) / sizeof(font[0]); i++)
        if (font[i].ch == ch)
            return font[i].rows;
    return NULL;
}

void render_text(const char *s, int x, int y, RenderColor c, int scale) {
    for (; *s; s++, x += 4 * scale) {
        const unsigned char *g = find_glyph(*s);
        if (!g)
            continue;
        for (int j = 0; j < 5; j++)
            for (int i = 0; i < 3; i++)
                if (g[j] & (4 >> i))
                    render_rect(x + i * scale, y + j * scale, scale, scale, c);
    }
}

int render_text_width(const char *s, int scale) {
    int n = (int)strlen(s);
    return n ? n * 4 * scale - scale : 0;
}

void render_blur_rect(int x, int y, int w, int h) {
    RenderColor copy[RENDER_H][RENDER_W];
    memcpy(copy, canvas, sizeof(canvas));
    for (int j = y; j < y + h; j++) {
        for (int i = x; i < x + w; i++) {
            if (i < 0 || i >= RENDER_W || j < 0 || j >= RENDER_H)
                continue;
            int sum[3] = { 0, 0, 0 }, n = 0;
            for (int yy = j - 2; yy <= j + 2; yy++) {
                for (int xx = i - 2; xx <= i + 2; xx++) {
                    if (xx < 0 || xx >= RENDER_W || yy < 0 || yy >= RENDER_H)
                        continue;
                    int rgb[3];
                    color_to_rgb(copy[yy][xx], rgb);
                    for (int k = 0; k < 3; k++)
                        sum[k] += rgb[k];
                    n++;
                }
            }
            for (int k = 0; k < 3; k++)
                sum[k] /= n;
            canvas[j][i] = rgb_to_color(sum);
        }
    }
}

static int get_pair(RenderColor fg, RenderColor bg) {
    int pair = pair_of[fg][bg];
    if (pair)
        return pair;
    if (next_pair >= COLOR_PAIRS)
        return 0;
    pair = next_pair++;
    init_extended_pair(pair, fg, bg);
    pair_of[fg][bg] = pair;
    return pair;
}

static void offsets(int *off_x, int *off_y) {
    *off_x = (COLS - RENDER_W) / 2;
    *off_y = (LINES - CELL_ROWS) / 2;
}

static void draw_too_small(void) {
    erase();
    mvprintw(LINES / 2 - 1, 1, "Terminal too small.");
    mvprintw(LINES / 2, 1, "Need %dx%d, now %dx%d", RENDER_W, CELL_ROWS, COLS, LINES);
    refresh();
}

void render_present(void) {
    if (COLS < RENDER_W || LINES < CELL_ROWS) {
        draw_too_small();
        return;
    }
    int off_x, off_y;
    offsets(&off_x, &off_y);
    static const wchar_t half[] = L"▀";
    for (int row = 0; row < CELL_ROWS; row++) {
        for (int x = 0; x < RENDER_W; x++) {
            RenderColor top = canvas[row * 2][x], bottom = canvas[row * 2 + 1][x];
            int pair = get_pair(top, bottom);
            cchar_t cell;
            setcchar(&cell, half, A_NORMAL, 0, &pair);
            mvadd_wch(row + off_y, x + off_x, &cell);
        }
    }
    refresh();
}

int render_poll(RenderEvent *ev, int timeout_ms) {
    ev->type = RENDER_EVENT_NONE;
    timeout(timeout_ms);
    int ch = getch();
    if (ch == ERR)
        return 0;
    if (ch == KEY_RESIZE) {
        erase();
        clearok(stdscr, TRUE);
        return 0;
    }
    if (ch == KEY_MOUSE) {
        MEVENT m;
        if (getmouse(&m) != OK)
            return 0;
        if (m.bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED))
            ev->type = RENDER_EVENT_MOUSE;
        else if (m.bstate & REPORT_MOUSE_POSITION)
            ev->type = RENDER_EVENT_HOVER;
        else
            return 0;
        int off_x, off_y;
        offsets(&off_x, &off_y);
        ev->x = m.x - off_x;
        ev->y = (m.y - off_y) * 2;
        return 1;
    }
    ev->type = RENDER_EVENT_KEY;
    ev->key = ch;
    return 1;
}
