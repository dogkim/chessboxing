#include "chess_rules.h"

#include <stdlib.h>
#include <string.h>

#define QUIET_DRAW_PLIES 40 /* 양쪽 합쳐 20수 */
#define REPEAT_DRAW_COUNT 3


/* 기본 구현 */
/* 일단 움직인다. 잡는다. 왕을 잡으면? 끝.

어떻게 움직이나요

말마다 갈 수 있는 위치 검사
    검사하다 상대 기물이면 잡기 가능 + 뒤로 못감
        잡았는데 상대 킹이면 끝
    아군 기물이면 더 이상 못 감.

부가 기능
1. 3수 동형 무승부
2. 기물 부족 무승부
3. 20수 무승부
4. 스테일 메이트
5. 시간 제한

1. 앙파상? 애초에 폰 2칸 전진 X
2. 캐슬링? 없음
*/





static int sign(int v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

int chess_in_board(int r, int c) {
    return r >= 0 && r < CHESS_SIZE && c >= 0 && c < CHESS_SIZE;
}

static void remember_position(Chess *g) {
    if (g->history_len == CHESS_HISTORY_MAX) {
        memmove(g->history, g->history + 1, sizeof(ChessPosition) * (CHESS_HISTORY_MAX - 1));
        g->history_len--;
    }

    ChessPosition *p = &g->history[g->history_len++];
    memcpy(p->board, g->board, sizeof(g->board));
    p->turn = g->turn;
}

void chess_init(Chess *g) {

    //기본 세팅. 0행이 흑 쪽, 5행이 백 쪽
    static const signed char start[CHESS_SIZE][CHESS_SIZE] = {
        { -CHESS_ROOK, -CHESS_KNIGHT, -CHESS_QUEEN, -CHESS_KING, -CHESS_KNIGHT, -CHESS_ROOK },
        { -CHESS_PAWN, -CHESS_PAWN,   -CHESS_PAWN,  -CHESS_PAWN, -CHESS_PAWN,   -CHESS_PAWN },
        { 0 },
        { 0 },
        {  CHESS_PAWN,  CHESS_PAWN,    CHESS_PAWN,   CHESS_PAWN,  CHESS_PAWN,    CHESS_PAWN },
        {  CHESS_ROOK,  CHESS_KNIGHT,  CHESS_QUEEN,  CHESS_KING,  CHESS_KNIGHT,  CHESS_ROOK },
    };

    memset(g, 0, sizeof(*g));
    memcpy(g->board, start, sizeof(g->board));

    //기물마다 1부터 번호 붙이기
    unsigned char id = 1;
    for (int r = 0; r < CHESS_SIZE; r++) {
        for (int c = 0; c < CHESS_SIZE; c++) {
            if (g->board[r][c] != CHESS_EMPTY) {
                g->piece_id[r][c] = id++;
            }
        }
    }
    
    g->turn = CHESS_WHITE;
    g->result = CHESS_ONGOING;
    remember_position(g);
}

/*현재 칸과 도착칸 사이에 기물이 있는지 체크, 비어 있으면 1*/
static int path_clear(const Chess *g, int r1, int c1, int r2, int c2) {

    //한 칸씩 갈 방향 (-1, 0, 1)
    int step_r = sign(r2 - r1), step_c = sign(c2 - c1);

    for (int r = r1 + step_r, c = c1 + step_c; r != r2 || c != c2; r += step_r, c += step_c) {
        if (g->board[r][c] != CHESS_EMPTY){
            return 0;
        }
    }
    return 1;
}

/* 차례와 도착 칸의 내 기물을 빼고, 기물의 움직임만 본다 */
static int piece_reaches(const Chess *g, int r1, int c1, int r2, int c2) {
    int p = g->board[r1][c1];
    int row_diff = r2 - r1, col_diff = c2 - c1;          /* 몇 칸, 어느 방향 */
    int row_dist = abs(row_diff), col_dist = abs(col_diff); /* 방향 뺀 거리 */
    int target = g->board[r2][c2];

    if (row_diff == 0 && col_diff == 0)
        return 0;
    switch (abs(p)) {
    case CHESS_PAWN:
        if (row_diff != -sign(p))
            return 0;
        return col_diff == 0 ? target == CHESS_EMPTY : col_dist == 1 && target != CHESS_EMPTY;
    case CHESS_KNIGHT:
        return row_dist * col_dist == 2;
    case CHESS_ROOK:
        return (row_diff == 0 || col_diff == 0) && path_clear(g, r1, c1, r2, c2);
    case CHESS_QUEEN:
        return (row_diff == 0 || col_diff == 0 || row_dist == col_dist) &&
               path_clear(g, r1, c1, r2, c2);
    case CHESS_KING:
        return row_dist <= 1 && col_dist <= 1;
    default:
        return 0;
    }
}

int chess_can_move(const Chess *g, int r1, int c1, int r2, int c2) {
    if (g->result != CHESS_ONGOING) {
        return 0;
    }
    if (!chess_in_board(r1, c1) || !chess_in_board(r2, c2)) {
        return 0;
    }

    int p = g->board[r1][c1], target = g->board[r2][c2];

    if (p == CHESS_EMPTY || sign(p) != g->turn) {
        return 0;
    }
    if (target != CHESS_EMPTY && sign(target) == g->turn){
        return 0;
    }
    return piece_reaches(g, r1, c1, r2, c2);
}

/* (r, c)의 기물이 갈 수 있는 칸이 하나라도 있으면 1 */
static int piece_has_move(const Chess *g, int r, int c) {
    for (int to_r = 0; to_r < CHESS_SIZE; to_r++) {
        for (int to_c = 0; to_c < CHESS_SIZE; to_c++) {
            if (chess_can_move(g, r, c, to_r, to_c)) {
                return 1;
            }
        }
    }
    return 0;
}

/* 지금 차례인 쪽이 둘 수 있는 수가 하나라도 있으면 1 */
int chess_has_move(const Chess *g) {
    for (int r = 0; r < CHESS_SIZE; r++) {
        for (int c = 0; c < CHESS_SIZE; c++) {
            if (sign(g->board[r][c]) != g->turn) {
                continue; /* 빈칸(sign 0)이나 상대 기물은 건너뜀 */
            }
            if (piece_has_move(g, r, c)) {
                return 1;
            }
        }
    }
    return 0;
}

static int insufficient_material(const Chess *g) {
    int others = 0, knights = 0;
    for (int r = 0; r < CHESS_SIZE; r++) {
        for (int c = 0; c < CHESS_SIZE; c++) {
            int kind = abs(g->board[r][c]);
            if (kind == CHESS_EMPTY || kind == CHESS_KING)
                continue;
            others++;
            if (kind == CHESS_KNIGHT)
                knights++;
        }
    }
    return others == 0 || (others == 1 && knights == 1);
}

static int repeated(const Chess *g) {
    const ChessPosition *now = &g->history[g->history_len - 1];
    int count = 0;
    for (int i = 0; i < g->history_len; i++)
        if (g->history[i].turn == now->turn &&
            memcmp(g->history[i].board, now->board, sizeof(now->board)) == 0)
            count++;
    return count >= REPEAT_DRAW_COUNT;
}

static void update_result(Chess *g) {
    if (insufficient_material(g))
        g->result = CHESS_DRAW_MATERIAL;
    else if (g->quiet_plies >= QUIET_DRAW_PLIES)
        g->result = CHESS_DRAW_QUIET;
    else if (repeated(g))
        g->result = CHESS_DRAW_REPETITION;
    else if (!chess_has_move(g))
        g->result = CHESS_DRAW_NO_MOVES;
}

int chess_apply(Chess *g, int r1, int c1, int r2, int c2) {
    if (!chess_can_move(g, r1, c1, r2, c2))
        return 0;

    int p = g->board[r1][c1], target = g->board[r2][c2];
    int irreversible = target != CHESS_EMPTY || abs(p) == CHESS_PAWN;

    g->board[r2][c2] = (signed char)p;
    g->board[r1][c1] = CHESS_EMPTY;
    g->piece_id[r2][c2] = g->piece_id[r1][c1]; /* 잡힌 기물의 번호는 덮여서 사라진다 */
    g->piece_id[r1][c1] = 0;
    if (abs(p) == CHESS_PAWN && (r2 == 0 || r2 == CHESS_SIZE - 1))
        g->board[r2][c2] = (signed char)(sign(p) * CHESS_QUEEN);

    if (abs(target) == CHESS_KING) {
        g->result = sign(p) == CHESS_WHITE ? CHESS_WHITE_WINS : CHESS_BLACK_WINS;
        return 1;
    }

    g->turn = -g->turn;
    g->quiet_plies = irreversible ? 0 : g->quiet_plies + 1;
    if (irreversible)
        g->history_len = 0; /* 잡거나 폰을 움직이면 이전 배치는 다시 나올 수 없다 */
    remember_position(g);
    update_result(g);
    return 1;
}

void chess_pass(Chess *g) {
    if (g->result != CHESS_ONGOING)
        return;
    g->turn = -g->turn;
    g->quiet_plies++;
    remember_position(g);
    update_result(g);
}

int chess_is_attacked(const Chess *g, int r, int c, int by) {
    for (int r1 = 0; r1 < CHESS_SIZE; r1++) {
        for (int c1 = 0; c1 < CHESS_SIZE; c1++) {
            int p = g->board[r1][c1];
            if (p == CHESS_EMPTY || sign(p) != by)
                continue;
            if (abs(p) == CHESS_PAWN) {
                /* 폰은 빈칸으로도 대각선을 공격한다 */
                if (r - r1 == -by && abs(c - c1) == 1)
                    return 1;
            } else if (piece_reaches(g, r1, c1, r, c)) {
                return 1;
            }
        }
    }
    return 0;
}

int chess_king_in_danger(const Chess *g, int side) {
    for (int r = 0; r < CHESS_SIZE; r++)
        for (int c = 0; c < CHESS_SIZE; c++)
            if (g->board[r][c] == side * CHESS_KING)
                return chess_is_attacked(g, r, c, -side);
    return 0;
}
