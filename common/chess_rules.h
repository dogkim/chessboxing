#ifndef CHESS_RULES_H
#define CHESS_RULES_H

#define CHESS_SIZE 6
#define CHESS_HISTORY_MAX 64 // 41개면 충분
#define CHESS_PIECE_MAX 24   /* 처음 기물 수, 기물 번호는 1~24 */

/* 칸 값: 0은 빈칸, 양수는 백, 음수는 흑 */
enum { CHESS_EMPTY, CHESS_PAWN, CHESS_KNIGHT, CHESS_ROOK, CHESS_QUEEN, CHESS_KING };

enum { CHESS_WHITE = 1, CHESS_BLACK = -1 };

typedef enum {
    CHESS_ONGOING,
    CHESS_WHITE_WINS,
    CHESS_BLACK_WINS,
    CHESS_DRAW_MATERIAL,
    CHESS_DRAW_QUIET,
    CHESS_DRAW_REPETITION,
    CHESS_DRAW_NO_MOVES
} ChessResult;

typedef struct {
    signed char board[CHESS_SIZE][CHESS_SIZE];
    int turn;
} ChessPosition;

typedef struct {
    signed char board[CHESS_SIZE][CHESS_SIZE]; /* [행][열], 0행이 흑 쪽 */
    unsigned char piece_id[CHESS_SIZE][CHESS_SIZE]; /* 칸에 있는 기물의 번호, 빈칸은 0. 기물을 따라 움직인다 */
    int turn;
    int quiet_plies;                           /* 기물을 잡거나 폰을 움직이지 않은 수 */
    ChessResult result;
    ChessPosition history[CHESS_HISTORY_MAX];
    int history_len;
} Chess;

void chess_init(Chess *g);
int chess_in_board(int r, int c);
int chess_can_move(const Chess *g, int r1, int c1, int r2, int c2);
int chess_apply(Chess *g, int r1, int c1, int r2, int c2);
void chess_pass(Chess *g);
int chess_is_attacked(const Chess *g, int r, int c, int by);
int chess_king_in_danger(const Chess *g, int side);
int chess_has_move(const Chess *g);

#endif
