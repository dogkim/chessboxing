#include "chess_view.h"

#include <stdlib.h>

#include "render.h"

#define COLOR_LIGHT 187        /* 밝은 칸: 크림색 */
#define COLOR_DARK 107         /* 어두운 칸: 올리브 초록 */
#define COLOR_WHITE_SIDE 210   /* 백(빨강) 기물: 밝은 빨강 */
#define COLOR_BLACK_SIDE 24    /* 흑(파랑) 기물: 어두운 파랑 */
#define COLOR_WHITE_SHADOW 131 /* 백 기물 그림자: 진한 빨강 */
#define COLOR_BLACK_SHADOW 17  /* 흑 기물 그림자: 남색 */
#define COLOR_PICK 109         /* 고른 기물 칸: 회청색 */
#define COLOR_CURSOR 231       /* 커서 모서리: 흰색 */
#define CURSOR_CORNER_LEN 3    /* 커서 모서리 한 변의 길이 (픽셀) */
#define COLOR_MOVE 241         /* 이동 가능한 칸 점: 진회색 */
#define COLOR_DANGER 196

/* 체력 디버프 구간 (제안값) */
#define STAMINA_SHAKE 70
#define STAMINA_BLUR 40

/* 손떨림: 체력이 TREMOR_START 아래로 내려가면 생기고,
 * 체력 TREMOR_END에서 TREMOR_MAX_PERCENT까지 직선으로 올라간다 */
#define TREMOR_START 70
#define TREMOR_END 0
#define TREMOR_MAX_PERCENT 35

/* 시야 흐림 1단계: 체력 STAMINA_BLUR 아래에서 커서 주변 3x3 빼고 흐려진다.
 * 2단계: 체력 BLIND_START 아래로 내려가면 기물이 하나씩 물음표로 바뀌고(종류 구분 불가),
 * 체력 BLIND_END에서 BLIND_MAX_PIECES개까지 늘어난다 */
#define BLIND_START 20
#define BLIND_END 0
#define BLIND_MAX_PIECES 4

/* 지금 체력에서 도착 칸이 옆 칸으로 바뀔 확률(%) */
static int tremor_percent(int stamina) {
    if (stamina >= TREMOR_START)
        return 0;
    if (stamina <= TREMOR_END)
        return TREMOR_MAX_PERCENT;
    return (TREMOR_START - stamina) * TREMOR_MAX_PERCENT / (TREMOR_START - TREMOR_END);
}

/* 도착 칸 (*r, *c)을 주변 8칸 중 그 기물이 갈 수 있는 칸 하나로 바꾼다. 없으면 그대로 둔다 */
static void tremor_target(const Chess *g, int from_r, int from_c, int *r, int *c) {
    int cand_r[8], cand_c[8], n = 0;
    for (int nr = *r - 1; nr <= *r + 1; nr++) {
        for (int nc = *c - 1; nc <= *c + 1; nc++) {
            if ((nr == *r && nc == *c) || !chess_can_move(g, from_r, from_c, nr, nc))
                continue;
            cand_r[n] = nr;
            cand_c[n] = nc;
            n++;
        }
    }
    if (n > 0) {
        int k = rand() % n;
        *r = cand_r[k];
        *c = cand_c[k];
    }
}

/* 나이트는 주변 칸에 거의 못 가서, 갈 수 있는 다른 칸 전체 중 하나로 바꾼다. 없으면 그대로 둔다 */
static void tremor_knight(const Chess *g, int from_r, int from_c, int *r, int *c) {
    int cand_r[8], cand_c[8], n = 0;
    for (int nr = 0; nr < CHESS_SIZE; nr++) {
        for (int nc = 0; nc < CHESS_SIZE; nc++) {
            if ((nr == *r && nc == *c) || !chess_can_move(g, from_r, from_c, nr, nc))
                continue;
            cand_r[n] = nr;
            cand_c[n] = nc;
            n++;
        }
    }
    if (n > 0) {
        int k = rand() % n;
        *r = cand_r[k];
        *c = cand_c[k];
    }
}

static const char *const pawn_rows[] = {
    "       ", "       ", "  ###  ", "  ###  ", "   #   ", "  ###  ", " ##### "
};
static const char *const knight_rows[] = {
    "  ## # ", " ## ## ", "#######", "#  ### ", "   ### ", " ##### ", " ##### "
};
static const char *const rook_rows[] = {
    " # # # ", " ##### ", "  ###  ", "  ###  ", "  ###  ", " ##### ", " ##### "
};
static const char *const queen_rows[] = {
    "# # # #", "# # # #", " ##### ", " ##### ", "  ###  ", " ##### ", " ##### "
};
static const char *const king_rows[] = {
    "   #   ", "  ###  ", "   #   ", " ##### ", " ##### ", "  ###  ", " ##### "
};

/* 시야 흐림으로 종류를 알 수 없는 기물 */
static const char *const unknown_rows[] = {
    "  ###  ", " #   # ", "     # ", "   ##  ", "   #   ", "       ", "   #   "
};
static const RenderSprite unknown_sprite = { 7, 7, unknown_rows };

static const RenderSprite *sprite_of(int kind) {
    static const RenderSprite sprites[] = {
        { 7, 7, pawn_rows }, { 7, 7, knight_rows }, { 7, 7, rook_rows },
        { 7, 7, queen_rows }, { 7, 7, king_rows },
    };
    return &sprites[kind - CHESS_PAWN];
}

void chess_view_init(ChessView *v) {
    v->cursor_r = CHESS_SIZE - 1;
    v->cursor_c = 3;
    v->selected = 0;
    v->selected_r = v->selected_c = 0;
    v->flip = 0;
    v->stamina = 100;
    v->frame = 0;

    /* 숨는 순서를 섞는다 (Fisher-Yates) */
    unsigned char order[CHESS_PIECE_MAX];                       
    for (int i = 0; i < CHESS_PIECE_MAX; i++)
        order[i] = (unsigned char)(i + 1);
    for (int i = CHESS_PIECE_MAX - 1; i > 0; i--) {
        int j = rand() % (i + 1);
        unsigned char t = order[i];
        order[i] = order[j];
        order[j] = t;
    }
    v->hide_rank[0] = 0;
    for (int i = 0; i < CHESS_PIECE_MAX; i++)
        v->hide_rank[order[i]] = (unsigned char)i;
}

/* 내 편(CHESS_WHITE 또는 CHESS_BLACK)을 정한다.
 * 흑이면 판을 뒤집어 내 기물이 아래에 오게 하고, 커서는 내 킹 위에 둔다. */
void chess_view_set_side(ChessView *v, const Chess *g, int side) {
    v->flip = side == CHESS_BLACK;
    v->selected = 0;
    for (int r = 0; r < CHESS_SIZE; r++)
        for (int c = 0; c < CHESS_SIZE; c++)
            if (g->board[r][c] == side * CHESS_KING) {
                v->cursor_r = r;
                v->cursor_c = c;
            }
}

/* 지금 체력에서 숨길 기물 수 */
static int hidden_count(int stamina) {
    if (stamina >= BLIND_START)
        return 0;
    if (stamina <= BLIND_END)
        return BLIND_MAX_PIECES;
    return (BLIND_START - stamina) * BLIND_MAX_PIECES / (BLIND_START - BLIND_END);
}

/* (r, c)의 기물 종류를 가려야 하면 1.
 * 살아 있는 기물 중 숨는 순서가 앞선 것부터 hidden_count개를 숨긴다.
 * 숨은 기물이 잡히면 다음 순서의 기물이 대신 숨는다. */
static int piece_hidden(const Chess *g, const ChessView *v, int r, int c) {
    int k = hidden_count(v->stamina);
    int id = g->piece_id[r][c];
    if (k == 0 || id == 0)
        return 0;
    int ahead = 0; /* 나보다 먼저 숨는 살아 있는 기물 수 */
    for (int rr = 0; rr < CHESS_SIZE; rr++)
        for (int cc = 0; cc < CHESS_SIZE; cc++) {
            int other = g->piece_id[rr][cc];
            if (other && v->hide_rank[other] < v->hide_rank[id])
                ahead++;
        }
    return ahead < k;
}

static void square_origin(const ChessView *v, int r, int c, int *x, int *y) {
    int row = v->flip ? CHESS_SIZE - 1 - r : r;
    int col = v->flip ? CHESS_SIZE - 1 - c : c;
    *x = CHESS_VIEW_X + col * CHESS_VIEW_SQUARE;
    *y = CHESS_VIEW_Y + row * CHESS_VIEW_SQUARE;
}

/* size x size 칸의 네 모서리에 len 길이의 ㄱ자 표시를 그린다 */
static void draw_corners(int x, int y, int size, int len, RenderColor color) {
    int right = x + size - 1, bottom = y + size - 1;
    /* 왼쪽 위 */
    render_rect(x, y, len, 1, color);
    render_rect(x, y, 1, len, color);
    /* 오른쪽 위 */
    render_rect(right - len + 1, y, len, 1, color);
    render_rect(right, y, 1, len, color);
    /* 왼쪽 아래 */
    render_rect(x, bottom, len, 1, color);
    render_rect(x, bottom - len + 1, 1, len, color);
    /* 오른쪽 아래 */
    render_rect(right - len + 1, bottom, len, 1, color);
    render_rect(right, bottom - len + 1, 1, len, color);
}

static int shake_offset(const ChessView *v) {
    if (v->stamina >= STAMINA_SHAKE)
        return 0;
    int period = v->stamina < STAMINA_BLUR ? 4 : 8;
    int phase = (int)(v->frame / 2 % period);
    
    if (phase == 0)
        return 1;           /* 주기 처음: 오른쪽 */
    if (phase == period / 2)
        return -1;          /* 주기 절반: 왼쪽 */
    return 0;               /* 나머지: 제자리 */
}

void chess_view_draw(const Chess *g, const ChessView *v) {
    /* 판 흔들림 (좌우 픽셀) */
    int dx = shake_offset(v);

    for (int r = 0; r < CHESS_SIZE; r++) {
        for (int c = 0; c < CHESS_SIZE; c++) {
            /* 칸 (고른 기물 칸은 하늘빛으로) */
            int x, y;
            square_origin(v, r, c, &x, &y);
            x += dx;
            int picked = v->selected && r == v->selected_r && c == v->selected_c;
            RenderColor square;
            if (picked)
                square = COLOR_PICK;
            else if ((r + c) % 2 == 0)
                square = COLOR_LIGHT;
            else
                square = COLOR_DARK;
            render_rect(x, y, CHESS_VIEW_SQUARE, CHESS_VIEW_SQUARE, square);
            /* 기물 (가려진 기물은 물음표) */
            int p = g->board[r][c];
            if (p != CHESS_EMPTY) {
                const RenderSprite *s = piece_hidden(g, v, r, c) ? &unknown_sprite : sprite_of(abs(p));
                render_sprite(s, x + 1, y + 1, p > 0 ? COLOR_WHITE_SHADOW : COLOR_BLACK_SHADOW); /* 오른쪽 아래 1픽셀 그림자 */
                render_sprite(s, x, y, p > 0 ? COLOR_WHITE_SIDE : COLOR_BLACK_SIDE);
            }
        }
    }

    /* 시야 흐림 (커서 주변 3x3 제외) */
    if (v->stamina < STAMINA_BLUR) {
        for (int r = 0; r < CHESS_SIZE; r++) {
            for (int c = 0; c < CHESS_SIZE; c++) {
                if (abs(r - v->cursor_r) <= 1 && abs(c - v->cursor_c) <= 1)
                    continue;
                int x, y;
                square_origin(v, r, c, &x, &y);
                render_blur_rect(x + dx, y, CHESS_VIEW_SQUARE, CHESS_VIEW_SQUARE);
            }
        }
    }

    /* 이동 가능한 칸 점 */
    if (v->selected) {
        for (int r = 0; r < CHESS_SIZE; r++) {
            for (int c = 0; c < CHESS_SIZE; c++) {
                if (!chess_can_move(g, v->selected_r, v->selected_c, r, c))
                    continue;
                int x, y;
                square_origin(v, r, c, &x, &y);
                render_rect(x + dx + 3, y + 3, 2, 2, COLOR_MOVE);
            }
        }
    }

    /* 커서 (네 모서리만) */
    int x, y;
    square_origin(v, v->cursor_r, v->cursor_c, &x, &y);
    draw_corners(x + dx, y, CHESS_VIEW_SQUARE, CURSOR_CORNER_LEN, COLOR_CURSOR);

    /* 체크 경고 */
    if (chess_king_in_danger(g, g->turn))
        render_text("CHECK!", 77, 28, COLOR_DANGER, 1);
}

void chess_view_move_cursor(ChessView *v, int dr, int dc) {
    if (v->flip) {
        dr = -dr;
        dc = -dc;
    }
    int r = v->cursor_r + dr, c = v->cursor_c + dc;

    /* 판 밖으로 나가면 가장자리 칸에 멈춘다 */
    if (r < 0)
        r = 0;
    if (r >= CHESS_SIZE)
        r = CHESS_SIZE - 1;
    if (c < 0)
        c = 0;
    if (c >= CHESS_SIZE)
        c = CHESS_SIZE - 1;

    v->cursor_r = r;
    v->cursor_c = c;
}

int chess_view_pick(const ChessView *v, int x, int y, int *r, int *c) {
    int col = (x - CHESS_VIEW_X) / CHESS_VIEW_SQUARE;
    int row = (y - CHESS_VIEW_Y) / CHESS_VIEW_SQUARE;
    if (x < CHESS_VIEW_X || y < CHESS_VIEW_Y || col >= CHESS_SIZE || row >= CHESS_SIZE)
        return 0;
    *r = v->flip ? CHESS_SIZE - 1 - row : row;
    *c = v->flip ? CHESS_SIZE - 1 - col : col;
    return 1;
}

/* 수를 두면 1, 그 외에는 0을 돌려준다 */
int chess_view_select(ChessView *v, Chess *g, int r, int c) {
    v->cursor_r = r;
    v->cursor_c = c;

    if (v->selected) {
        /* 체력이 낮을수록 손이 떨려 주변의 갈 수 있는 다른 칸에 둘 수 있다. 그런 칸이 없으면 그대로 */
        if (chess_can_move(g, v->selected_r, v->selected_c, r, c) &&
            rand() % 100 < tremor_percent(v->stamina)) {
            if (abs(g->board[v->selected_r][v->selected_c]) == CHESS_KNIGHT)
                tremor_knight(g, v->selected_r, v->selected_c, &r, &c);
            else
                tremor_target(g, v->selected_r, v->selected_c, &r, &c);
        }
        if (chess_apply(g, v->selected_r, v->selected_c, r, c)) {
            v->selected = 0;
            return 1;
        }
        v->selected = 0;
        if (r == v->selected_r && c == v->selected_c)
            return 0;
    }

    int p = g->board[r][c];
    if (p != CHESS_EMPTY && (p > 0) == (g->turn > 0)) {
        v->selected = 1;
        v->selected_r = r;
        v->selected_c = c;
    }
    return 0;
}
