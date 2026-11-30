#ifndef CHESS_VIEW_H
#define CHESS_VIEW_H

#include "chess_rules.h"

/* 체스판 칸 크기와 위치 (캔버스 픽셀) */
#define CHESS_VIEW_SQUARE 8
#define CHESS_VIEW_X 26
#define CHESS_VIEW_Y 10

typedef struct {
    int cursor_r, cursor_c;  /* 화면 기준이 아니라 판 기준 칸 */
    int selected;
    int selected_r, selected_c;
    int flip;                /* 1이면 흑 시점으로 판을 뒤집는다 */
    int stamina;             /* 0~100, 낮을수록 디버프가 강해진다 */
    unsigned long frame;
    /* 시야 흐림: 기물 번호별 숨는 순서(0이 가장 먼저 숨음). 게임 시작마다 랜덤 */
    unsigned char hide_rank[CHESS_PIECE_MAX + 1];
} ChessView;

void chess_view_init(ChessView *v);
void chess_view_set_side(ChessView *v, const Chess *g, int side);
void chess_view_draw(const Chess *g, const ChessView *v);
void chess_view_move_cursor(ChessView *v, int dr, int dc);
int chess_view_pick(const ChessView *v, int x, int y, int *r, int *c);
int chess_view_select(ChessView *v, Chess *g, int r, int c);

#endif
