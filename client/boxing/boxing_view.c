#include "boxing_view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "boxing_rules.h"
#include "sprite_file.h"

/* 색 (xterm 256색, 제안값). _H는 붉은 화면(맞았을 때) 색 */
#define COLOR_CROWD 235
#define COLOR_CROWD_H 52
#define COLOR_CROWD_DOT1 60
#define COLOR_CROWD_DOT1_H 88
#define COLOR_CROWD_DOT2 96
#define COLOR_CROWD_DOT2_H 131
#define COLOR_ROPE 255
#define COLOR_ROPE_H 217
#define COLOR_ROPE_RED 167
#define COLOR_ROPE_RED_H 203
#define COLOR_FLOOR 60
#define COLOR_FLOOR_H 95
#define COLOR_FLOOR_LINE 59
#define COLOR_FLOOR_LINE_H 88

#define COLOR_RED_SIDE 160     /* 빨강 편 글러브 */
#define COLOR_RED_SHADOW 88
#define COLOR_BLUE_SIDE 26     /* 파랑 편 글러브 */
#define COLOR_BLUE_SHADOW 18

#define COLOR_SKIN 180         /* 팔뚝. 몸 스프라이트의 K, S와 같다 */
#define COLOR_SKIN_H 174
#define COLOR_OUTLINE 16
#define COLOR_OUTLINE_H 52

#define COLOR_HUD 232          /* HUD는 체스 데모와 같다 */
#define COLOR_BAR_BG 238
#define COLOR_HP 167
#define COLOR_MP 68
#define COLOR_ACCENT 220

#define COLOR_TEXT_SHADOW 16
#define COLOR_ATTACK 220
#define COLOR_DEFEND 75
#define COLOR_PERFECT 220
#define COLOR_GOOD 255
#define COLOR_MISS 203
#define COLOR_JUDGE_ON_HURT 231
#define COLOR_FLASH 231        /* 맞은 순간 상대를 칠하는 색 */
#define COLOR_WHOOSH 231       /* 스치는 선 */
#define COLOR_COUNTER 231
#define COLOR_BANNER 220
#define COLOR_NOTICE 203

#define COLOR_LANE_BG 233
#define COLOR_LANE_CENTER 231
#define COLOR_LANE_LINE 240
#define COLOR_LANE_PERFECT 29  /* 판정 구간 (한 단계 어두운 초록·주황) */
#define COLOR_LANE_GOOD 130
#define COLOR_LANE_INTRO 250
#define COLOR_LANE_IDLE 242
#define COLOR_LANE_THROW 220
#define COLOR_LANE_INCOMING 203
#define COLOR_LANE_COUNTER 213

/* 배치 (캔버스 픽셀, 제안값) */
#define HUD_H 8
#define CROWD_Y 8
#define CROWD_H 12
#define CROWD_DOTS 40
#define ROPE_Y1 20
#define ROPE_Y2 24
#define ROPE_Y3 28
#define FLOOR_Y 29

#define OPP_X 32               /* 상대 몸 스프라이트 왼쪽 위 */
#define OPP_Y 11
#define OPP_GLOVE_LX 11        /* 몸 기준 글러브 가운데 (화면 왼쪽 / 오른쪽) */
#define OPP_GLOVE_RX 25
#define OPP_GLOVE_Y 16
#define OPP_ELBOW_LX 6         /* 몸 기준 팔꿈치 (화면 왼쪽 / 오른쪽) */
#define OPP_ELBOW_RX 29
#define OPP_ELBOW_Y 24
#define OPP_ARM_R 2            /* 팔뚝 반지름 */
#define OPP_WRIST_R_MAX 6      /* 날아오는 펀치의 손목 반지름 */
#define OPP_PUNCH_SCALE_MAX 300 /* 펀치가 도착할 때 글러브 크기 % */
#define OPP_PUNCH_TARGET_DX 24  /* 펀치 끝 위치: 가운데에서 옆으로 */
#define OPP_PUNCH_TARGET_Y 34
#define OPP_DODGE_PX 8
#define ME_DODGE_PX 10          /* 내가 피하면 상대가 반대쪽으로 밀려 보인다 */
#define OPP_KO_DROP 18          /* 상대가 쓰러질 때 내려가는 픽셀 */
#define KO_STAR_MS 150          /* KO 별이 한 칸 도는 시간 */

#define MY_GLOVE_LX 4           /* 내 글러브 왼쪽 위 */
#define MY_GLOVE_RX 72
#define MY_GLOVE_Y 38
#define MY_WINDUP_DX 4          /* 펀치를 기다릴 때 그 글러브를 바깥으로 */
#define MY_WINDUP_DY 5          /* 아래로 */
#define MY_KO_DROP 24           /* 내가 쓰러질 때 글러브가 떨어지는 픽셀 */
#define WHOOSH_LEFT_X 6         /* 스치는 선 (화면 왼쪽 / 오른쪽) */
#define WHOOSH_RIGHT_X 84
#define WHOOSH_Y 13             /* 관중석 높이 (역할 글자·판정 문구와 겹치지 않게) */
#define SPARK_Y 33              /* 가드 불꽃 */
#define SPARK_SCALE 150

#define LANE_X 2
#define LANE_W 97
#define LANE_Y 54
#define LANE_H 6
#define LANE_CENTER 50          /* 박 시각에 막대가 오는 세로선 x */
#define LANE_PX_PER_BEAT 30     /* 100 BPM에서 1픽셀 = 20ms */

#define ROLE_X 2
#define ROLE_Y 31
#define JUDGE_Y 9
#define COUNTER_X 71           /* 오른쪽 두 줄 (판정 문구 아래) */
#define COUNTER_Y 21
#define BANNER_Y 30
#define NOTICE_Y 47

enum { SPR_OPP_BODY, SPR_OPP_BODY_HIT, SPR_OPP_GLOVE, SPR_MY_GLOVE, SPR_STAR, SPR_COUNT };

static const char *const sprite_files[SPR_COUNT] = {
    "opp_body.spr", "opp_body_hit.spr", "opp_glove.spr", "my_glove.spr", "fx_star.spr",
};

static SpriteImage sprites[SPR_COUNT];
static unsigned char dot_x[CROWD_DOTS], dot_y[CROWD_DOTS], dot_kind[CROWD_DOTS];

/* 관중 점 위치. 실행마다 같은 그림이 되도록 고정 시드의 간단한 난수를 쓴다 (rand() 상태를 건드리지 않는다) */
static void make_crowd(void) {
    unsigned seed = 462;
    for (int i = 0; i < CROWD_DOTS; i++) {
        seed = seed * 1103515245u + 12345u;
        dot_x[i] = (unsigned char)((seed >> 16) % (RENDER_W - 1));
        seed = seed * 1103515245u + 12345u;
        dot_y[i] = (unsigned char)(CROWD_Y + (seed >> 16) % (CROWD_H - 1));
        dot_kind[i] = (unsigned char)((seed >> 8) & 1);
    }
}

/*
 * 스프라이트 5개를 sprite_dir에서 읽는다. stderr를 쓸 수 있으므로 render_init() 전에 부른다.
 * 성공 0, 실패 -1 + err("경로: 줄 N: 이유").
 */
int boxing_view_load(const char *sprite_dir, char *err, size_t errlen) {
    char path[256];
    for (int i = 0; i < SPR_COUNT; i++) {
        int n = snprintf(path, sizeof(path), "%s/%s", sprite_dir, sprite_files[i]);
        if (n < 0 || (size_t)n >= sizeof(path)) {
            if (err && errlen)
                snprintf(err, errlen, "%s: 경로가 너무 깁니다", sprite_dir);
            return -1;
        }
        if (sprite_load(&sprites[i], path, err, errlen) != 0)
            return -1;
    }
    make_crowd();
    return 0;
}

static RenderColor pick(int hurt, RenderColor normal, RenderColor hurt_color) {
    return hurt ? hurt_color : normal;
}

static RenderColor side_color(int side) {
    return side > 0 ? COLOR_RED_SIDE : COLOR_BLUE_SIDE;
}

static RenderColor side_shadow(int side) {
    return side > 0 ? COLOR_RED_SHADOW : COLOR_BLUE_SHADOW;
}

/* 스프라이트 색 정하기: 편 색, 붉은 화면, 한 색 칠하기 */
typedef struct {
    RenderColor side, shadow;
    int hurt;
    RenderColor solid; /* 0이 아니면 모든 픽셀을 이 색으로 (맞은 순간 흰 번쩍) */
} Paint;

static const Paint PLAIN = { 0, 0, 0, 0 };

/* (x, y)가 왼쪽 위. scale %로 최근접 확대·축소, flip이면 좌우 반전 */
static void draw_image(const SpriteImage *img, int x, int y, int scale, int flip, const Paint *p) {
    if (scale < 10)
        scale = 10;
    int w = img->w * scale / 100, h = img->h * scale / 100;
    for (int dy = 0; dy < h; dy++) {
        int sy = dy * 100 / scale;
        for (int dx = 0; dx < w; dx++) {
            int sx = dx * 100 / scale;
            if (flip)
                sx = img->w - 1 - sx;
            int v = img->px[sy][sx];
            if (v)
                render_pixel(x + dx, y + dy, p->solid ? p->solid : sprite_color(img, v, p->side, p->shadow, p->hurt));
        }
    }
}

/* (cx, cy)가 가운데 */
static void draw_image_centered(const SpriteImage *img, int cx, int cy, int scale, int flip, const Paint *p) {
    if (scale < 10)
        scale = 10;
    int w = img->w * scale / 100, h = img->h * scale / 100;
    draw_image(img, cx - w / 2, cy - h / 2, scale, flip, p);
}

static int clamp100(int v) {
    return v < 0 ? 0 : v > 100 ? 100 : v;
}
/* 1픽셀 그림자를 깐 글자. centered면 x가 가운데 */
static void draw_text_shadow(const char *s, int x, int y, RenderColor c, int scale, int centered) {
    if (centered)
        x -= render_text_width(s, scale) / 2;
    render_text(s, x + 1, y + 1, COLOR_TEXT_SHADOW, scale);
    render_text(s, x, y, c, scale);
}

static void draw_bar(int x, int y, int w, int value, RenderColor c, int from_right) {
    render_rect(x, y, w, 2, COLOR_BAR_BG);
    int n = w * value / BOXING_GAUGE_MAX;
    render_rect(from_right ? x + w - n : x, y, n, 2, c);
}

/* 체스 데모와 같은 HUD: 왼쪽 내 체력·정신력, 오른쪽 상대 (오른쪽부터 채움), 가운데 라운드 */
static void draw_hud(const BoxingScene *s) {
    char round[8];
    render_rect(0, 0, RENDER_W, HUD_H, COLOR_HUD);
    draw_bar(2, 1, 39, s->my_hp, COLOR_HP, 0);
    draw_bar(2, 4, 39, s->my_mp, COLOR_MP, 0);
    draw_bar(59, 1, 39, s->opp_hp, COLOR_HP, 1);
    draw_bar(59, 4, 39, s->opp_mp, COLOR_MP, 1);
    snprintf(round, sizeof(round), "R%d", s->round);
    render_text(round, RENDER_W / 2 - render_text_width(round, 1) / 2, 2, COLOR_ACCENT, 1);
}

/* 관중석, 로프 3줄, 링 바닥. ox는 흔들림, world_dx는 내 회피 (관중은 반만 움직인다) */
static void draw_background(int hurt, int ox, int world_dx) {
    render_clear(pick(hurt, COLOR_CROWD, COLOR_CROWD_H));
    for (int i = 0; i < CROWD_DOTS; i++) {
        RenderColor c = dot_kind[i] ? pick(hurt, COLOR_CROWD_DOT1, COLOR_CROWD_DOT1_H)
                                    : pick(hurt, COLOR_CROWD_DOT2, COLOR_CROWD_DOT2_H);
        render_rect(dot_x[i] + ox + world_dx / 2, dot_y[i], 2, 2, c);
    }
    render_rect(0, ROPE_Y1, RENDER_W, 1, pick(hurt, COLOR_ROPE, COLOR_ROPE_H));
    render_rect(0, ROPE_Y2, RENDER_W, 1, pick(hurt, COLOR_ROPE_RED, COLOR_ROPE_RED_H));
    render_rect(0, ROPE_Y3, RENDER_W, 1, pick(hurt, COLOR_ROPE, COLOR_ROPE_H));

    render_rect(0, FLOOR_Y, RENDER_W, RENDER_H - FLOOR_Y, pick(hurt, COLOR_FLOOR, COLOR_FLOOR_H));
    static const int line_y[] = { 33, 38, 44, 51 };
    for (size_t k = 0; k < sizeof(line_y) / sizeof(line_y[0]); k++) {
        int dash = 6 + 2 * (int)k; /* 아래로 갈수록 길다 (원근) */
        int start = ((int)k * 5 + ox + world_dx) % (dash * 2) - dash * 2;
        for (int x = start; x < RENDER_W; x += dash * 2)
            render_rect(x, line_y[k], dash, 1, pick(hurt, COLOR_FLOOR_LINE, COLOR_FLOOR_LINE_H));
    }
}

static void draw_disk(int cx, int cy, int radius, RenderColor c) {
    for (int y = -radius; y <= radius; y++)
        for (int x = -radius; x <= radius; x++)
            if (x * x + y * y <= radius * radius + radius)
                render_pixel(cx + x, cy + y, c);
}

/* 팔꿈치에서 글러브까지 이어지는 팔뚝. 글러브가 어디로 가든 떨어지지 않는다. 손목 굵기는 글러브 크기를 따른다 */
static void draw_forearm(int ex, int ey, int gx, int gy, int scale, const Paint *p) {
    RenderColor skin = p->solid ? p->solid : pick(p->hurt, COLOR_SKIN, COLOR_SKIN_H);
    RenderColor outline = p->solid ? p->solid : pick(p->hurt, COLOR_OUTLINE, COLOR_OUTLINE_H);
    int wrist = OPP_ARM_R * scale / 100;
    if (wrist < OPP_ARM_R)
        wrist = OPP_ARM_R;
    if (wrist > OPP_WRIST_R_MAX)
        wrist = OPP_WRIST_R_MAX;
    int dx = gx - ex, dy = gy - ey;
    int steps = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    for (int pass = 0; pass < 2; pass++) { /* 테두리 먼저, 그 위에 피부 */
        for (int i = 0; i <= steps; i++) {
            int n = steps > 0 ? steps : 1;
            int radius = OPP_ARM_R + (wrist - OPP_ARM_R) * i / n;
            draw_disk(ex + dx * i / n, ey + dy * i / n, pass == 0 ? radius + 1 : radius,
                      pass == 0 ? outline : skin);
        }
    }
}

static void draw_opponent(const BoxingScene *s, int ox, int world_dx) {
    int opp_side = -s->my_side;
    Paint paint = { side_color(opp_side), side_shadow(opp_side), s->hurt, s->opp_flash ? COLOR_FLASH : 0 };
    const SpriteImage *body = &sprites[SPR_OPP_BODY];
    const SpriteImage *glove = &sprites[SPR_OPP_GLOVE];
    int dir = s->opp_dir < 0 ? -1 : 1;
    int bx = OPP_X + ox + world_dx, by = OPP_Y;
    int ko = s->ko > 0;
    BoxingOppPose pose = ko ? BOXING_OPP_IDLE : s->opp_pose;

    if (ko) {
        body = &sprites[SPR_OPP_BODY_HIT];
        by += OPP_KO_DROP * clamp100(s->ko_progress) / 100; /* 아래로 쓰러진다 */
    } else if (pose == BOXING_OPP_DODGE) {
        bx += OPP_DODGE_PX * dir;
    } else if (pose == BOXING_OPP_HIT) {
        body = &sprites[SPR_OPP_BODY_HIT];
        by -= 2; /* 뒤로 젖혀짐 */
    }

    /* 글러브 가운데·크기: [0] 화면 왼쪽, [1] 화면 오른쪽 */
    int gx[2] = { bx + OPP_GLOVE_LX, bx + OPP_GLOVE_RX };
    int gy[2] = { by + OPP_GLOVE_Y, by + OPP_GLOVE_Y };
    int gs[2] = { 100, 100 };
    int front = -1; /* 마지막(맨 앞)에 그릴 글러브 */

    if (ko) {
        gx[0] -= 5; gx[1] += 5;
        gy[0] += 9; gy[1] += 9; /* 팔이 늘어진다 */
    }
    switch (pose) {
    case BOXING_OPP_HIT:
        gx[0] -= 3; gx[1] += 3;
        gy[0] += 4; gy[1] += 4;
        break;
    case BOXING_OPP_GUARD:
        gx[0] = bx + 14; gx[1] = bx + 22;
        gy[0] = gy[1] = by + 10;
        break;
    case BOXING_OPP_WINDUP:
    case BOXING_OPP_PUNCH: {
        int k = dir < 0 ? 0 : 1;
        int wx = gx[k] + 6 * dir, wy = gy[k] - 3; /* 뒤로 뺀 자리 */
        gx[k] = wx;
        gy[k] = wy;
        gs[k] = 90;
        if (pose == BOXING_OPP_PUNCH) {
            int p = clamp100(s->opp_progress);
            int tx = RENDER_W / 2 + OPP_PUNCH_TARGET_DX * dir + ox;
            gx[k] = wx + (tx - wx) * p / 100;
            gy[k] = wy + (OPP_PUNCH_TARGET_Y - wy) * p / 100;
            gs[k] = 90 + (OPP_PUNCH_SCALE_MAX - 90) * p / 100;
        }
        front = k;
        break;
    }
    default:
        break;
    }

    draw_image(body, bx, by, 100, 0, &paint);
    int ex[2] = { bx + OPP_ELBOW_LX, bx + OPP_ELBOW_RX }, ey = by + OPP_ELBOW_Y;
    for (int k = 0; k < 2; k++) {
        if (k == front)
            continue;
        draw_forearm(ex[k], ey, gx[k], gy[k], gs[k], &paint);
        draw_image_centered(glove, gx[k], gy[k], gs[k], k == 1, &paint);
    }
    if (front >= 0) {
        draw_forearm(ex[front], ey, gx[front], gy[front], gs[front], &paint);
        draw_image_centered(glove, gx[front], gy[front], gs[front], front == 1, &paint);
    }

    if (pose == BOXING_OPP_HIT) {
        draw_image(&sprites[SPR_STAR], bx + 6, by, 100, 0, &PLAIN);
        draw_image(&sprites[SPR_STAR], bx + 25, by + 3, 100, 0, &PLAIN);
    }
    if (ko) {
        /* 머리 위를 도는 별 3개: 시각에 따라 자리를 돌린다 */
        static const int star_dx[] = { 4, 14, 24 }, star_dy[] = { -3, -6, -3 };
        int turn = (int)(s->now_ms / KO_STAR_MS % 3);
        for (int i = 0; i < 3; i++) {
            int k = (i + turn) % 3;
            draw_image(&sprites[SPR_STAR], bx + star_dx[k], by + star_dy[k], 100, 0, &PLAIN);
        }
    }
}

static void draw_my_gloves(const BoxingScene *s, int ox) {
    Paint paint = { side_color(s->my_side), side_shadow(s->my_side), s->hurt, 0 };
    const SpriteImage *glove = &sprites[SPR_MY_GLOVE];
    int dir = s->me_dir < 0 ? -1 : 1;
    int lx = MY_GLOVE_LX + ox, rx = MY_GLOVE_RX + ox, y = MY_GLOVE_Y;

    if (s->ko < 0) {
        /* 내가 쓰러짐: 두 글러브가 아래로 떨어진다 */
        int drop = MY_KO_DROP * clamp100(s->ko_progress) / 100;
        draw_image(glove, lx - drop / 3, y + drop, 100, 0, &paint);
        draw_image(glove, rx + drop / 3, y + drop, 100, 1, &paint);
        return;
    }

    switch (s->me_pose) {
    case BOXING_ME_JAB:
    case BOXING_ME_COUNTER: {
        int counter = s->me_pose == BOXING_ME_COUNTER;
        int p = counter ? 100 : clamp100(s->me_progress);
        int rest_x = (dir < 0 ? lx : rx) + glove->w / 2, rest_y = y + glove->h / 2;
        int tx = RENDER_W / 2 + (counter ? 0 : 6 * dir) + ox;
        int ty = counter ? 24 : 26;
        int target_scale = counter ? 90 : 60; /* 멀리 뻗을수록 작게 */
        int cx = rest_x + (tx - rest_x) * p / 100;
        int cy = rest_y + (ty - rest_y) * p / 100;
        int scale = 100 + (target_scale - 100) * p / 100;
        if (dir < 0)
            draw_image(glove, rx, y, 100, 1, &paint);
        else
            draw_image(glove, lx, y, 100, 0, &paint);
        draw_image_centered(glove, cx, cy, scale, dir > 0, &paint);
        return;
    }
    case BOXING_ME_WINDUP:
        /* 그 손을 바깥 아래로 뺀다 */
        if (dir < 0)
            lx += MY_WINDUP_DX * dir;
        else
            rx += MY_WINDUP_DX * dir;
        draw_image(glove, lx, y + (dir < 0 ? MY_WINDUP_DY : 0), 100, 0, &paint);
        draw_image(glove, rx, y + (dir > 0 ? MY_WINDUP_DY : 0), 100, 1, &paint);
        return;
    case BOXING_ME_GUARD:
        lx = 20 + ox;
        rx = 56 + ox;
        y = 33;
        break;
    case BOXING_ME_DODGE:
        lx += 3 * dir;
        rx += 3 * dir;
        break;
    default:
        break;
    }
    draw_image(glove, lx, y, 100, 0, &paint);
    draw_image(glove, rx, y, 100, 1, &paint);
}

/* 펀치가 옆으로 스쳐 지나가는 선 (제안서 그림의 흰 대시) */
static void draw_whoosh(int dir, int ox) {
    static const int dx[] = { 0, -4, 2 }, len[] = { 7, 9, 5 };
    int base = (dir < 0 ? WHOOSH_LEFT_X : WHOOSH_RIGHT_X) + ox;
    for (int i = 0; i < 3; i++)
        render_rect(base + dx[i] * (dir < 0 ? 1 : -1), WHOOSH_Y + i * 3, len[i], 1, COLOR_WHOOSH);
}

static RenderColor lane_color(BoxingLaneKind k) {
    switch (k) {
    case BOXING_LANE_INTRO: return COLOR_LANE_INTRO;
    case BOXING_LANE_THROW: return COLOR_LANE_THROW;
    case BOXING_LANE_INCOMING: return COLOR_LANE_INCOMING;
    case BOXING_LANE_COUNTER: return COLOR_LANE_COUNTER;
    default: return COLOR_LANE_IDLE;
    }
}

/* 세로선 양쪽 ms만큼을 가로선 위에 칠한다 */
static void draw_lane_zone(int ms, long long period, RenderColor c) {
    int px = (int)((ms * LANE_PX_PER_BEAT + period / 2) / period);
    render_rect(LANE_CENTER - px, LANE_Y + LANE_H / 2 - 1, px * 2 + 1, 2, c);
}

/*
 * 박자 레인: 박 막대가 오른쪽에서 왼쪽으로 와서 박 시각에 가운데 세로선을 지난다.
 * 세로선 둘레의 초록 구간에서 누르면 Perfect, 주황 구간이면 Good (내 정신력에 따라 좁아진다).
 */
static void draw_lane(const BoxingScene *s) {
    if (!s->beat || s->beat->bpm <= 0)
        return;
    long long period = 60000 / s->beat->bpm;
    int percent = boxing_window_percent(s->my_mp);

    render_rect(LANE_X, LANE_Y, LANE_W, LANE_H, COLOR_LANE_BG);
    render_rect(LANE_X, LANE_Y + LANE_H / 2 - 1, LANE_W, 2, COLOR_LANE_LINE);
    draw_lane_zone(BOXING_GOOD_MS * percent / 100, period, COLOR_LANE_GOOD);
    draw_lane_zone(BOXING_PERFECT_MS * percent / 100, period, COLOR_LANE_PERFECT);
    render_rect(LANE_CENTER, LANE_Y - 1, 1, LANE_H + 1, COLOR_LANE_CENTER);

    for (int i = 0; i < BOXING_VIEW_LANE; i++) {
        BoxingLaneKind k = s->lane[i];
        if (k == BOXING_LANE_NONE)
            continue;
        long long dt = beat_time(s->beat, s->lane_first + i) - s->now_ms;
        int x = LANE_CENTER + (int)(dt * LANE_PX_PER_BEAT / period);
        if (x < LANE_X || x >= LANE_X + LANE_W)
            continue;
        if (k == BOXING_LANE_IDLE)   /* 할 일 없는 박은 작게 */
            render_rect(x, LANE_Y + LANE_H / 2 - 1, 1, 2, lane_color(k));
        else
            render_rect(x, LANE_Y + 1, 1, LANE_H - 2, lane_color(k));
    }
}

static void draw_texts(const BoxingScene *s) {
    if (s->role != 0)
        draw_text_shadow(s->role > 0 ? "ATTACK" : "DEFEND", ROLE_X, ROLE_Y,
                         s->role > 0 ? COLOR_ATTACK : COLOR_DEFEND, 1, 0);
    if (s->counter_chance) {
        draw_text_shadow("COUNTER", COUNTER_X, COUNTER_Y, COLOR_COUNTER, 1, 0);
        draw_text_shadow("CHANCE", COUNTER_X, COUNTER_Y + 6, COLOR_COUNTER, 1, 0);
    }
    if (s->judge >= BOXING_MISS && s->judge <= BOXING_PERFECT) {
        static const char *const names[] = { "MISS", "GOOD", "PERFECT" };
        static const RenderColor colors[] = { COLOR_MISS, COLOR_GOOD, COLOR_PERFECT };
        /* 붉은 화면 위에서는 빨간 MISS가 안 보여서 흰색 (제안서 그림처럼) */
        RenderColor c = s->hurt ? COLOR_JUDGE_ON_HURT : colors[s->judge];
        draw_text_shadow(names[s->judge], RENDER_W / 2, JUDGE_Y, c, 2, 1);
    }
    if (s->banner)
        draw_text_shadow(s->banner, RENDER_W / 2, BANNER_Y, COLOR_BANNER, 3, 1);
    if (s->notice)
        draw_text_shadow(s->notice, RENDER_W / 2, NOTICE_Y, COLOR_NOTICE, 1, 1);
}

/*
 * 장면 하나를 캔버스에 그린다. 순서: 배경 → 상대 → 별·스치는 선·불꽃 → 내 글러브 → 글자 → 박자 레인 → HUD.
 * 흔들림(shake)은 HUD와 레인을 뺀 모든 것에 더한다.
 */
void boxing_view_draw(const BoxingScene *s) {
    int ox = s->shake;
    int world_dx = s->me_pose == BOXING_ME_DODGE ? -ME_DODGE_PX * (s->me_dir < 0 ? -1 : 1) : 0;

    draw_background(s->hurt, ox, world_dx);
    draw_opponent(s, ox, world_dx);
    if (s->hurt) {
        draw_image(&sprites[SPR_STAR], 16 + ox, 14, 100, 0, &PLAIN);
        draw_image(&sprites[SPR_STAR], 78 + ox, 18, 100, 0, &PLAIN);
        draw_image(&sprites[SPR_STAR], 68 + ox, 34, 100, 0, &PLAIN);
    }
    if (s->whoosh_dir)
        draw_whoosh(s->whoosh_dir, ox);
    if (s->spark)
        draw_image_centered(&sprites[SPR_STAR], RENDER_W / 2 + ox, SPARK_Y, SPARK_SCALE, 0, &PLAIN);
    draw_my_gloves(s, ox);
    draw_texts(s);
    draw_lane(s);
    draw_hud(s);
}
