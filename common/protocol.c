/*
 * 필드를 하나씩 네트워크 바이트 순서로 쓰고 읽는다.
 * 구조체를 memcpy로 보내면 패딩과 엔디언 때문에 다른 컴퓨터에서 깨질 수 있다.
 * 쓰기와 읽기는 필드 순서가 같으므로 fields() 하나로 처리한다.
 */
#include "protocol.h"

#include <arpa/inet.h>
#include <string.h>

typedef struct {
    uint8_t *buf;
    size_t pos, end;
    int writing, failed;
} Codec;

/* 1, 2, 4바이트 정수 하나를 쓰거나 읽는다. htons와 ntohs, htonl과 ntohl은 같은 변환이다 */
static void field(Codec *c, void *value, size_t size)
{
    uint8_t *wire = c->buf + c->pos;
    const void *from = c->writing ? value : wire;
    void *to = c->writing ? (void *)wire : value;
    uint16_t v16;
    uint32_t v32;

    if (c->failed || size > c->end - c->pos) {
        c->failed = 1;
        return;
    }
    if (size == 1) {
        memcpy(to, from, 1);
    } else if (size == 2) {
        memcpy(&v16, from, 2);
        v16 = htons(v16);
        memcpy(to, &v16, 2);
    } else {
        memcpy(&v32, from, 4);
        v32 = htonl(v32);
        memcpy(to, &v32, 4);
    }
    c->pos += size;
}

#define F(x) field(c, &(x), sizeof(x))

static void move_fields(Codec *c, ChessMove *m)
{
    F(m->from);
    F(m->to);
    F(m->promo);
    F(m->captured);
}

static void gauge_fields(Codec *c, uint8_t hp[], uint8_t mp[])
{
    for (int i = 0; i < PLAYER_COUNT; i++) {
        F(hp[i]);
        F(mp[i]);
    }
}

/* msg의 필드를 순서대로 쓰거나 읽는다. 성공 0, 모르는 종류거나 길이가 맞지 않으면 -1 */
static int fields(Codec *c, Message *msg)
{
    GameSnapshot *s = &msg->u.state;

    F(msg->type);
    switch (msg->type) {
    case MSG_JOIN:
        F(msg->u.join.token);
        break;
    case MSG_CHESS_MOVE:
        move_fields(c, &msg->u.move);
        break;
    case MSG_BOX_THROW:
    case MSG_BOX_DEFEND:
        F(msg->u.box.beat);
        F(msg->u.box.action);
        F(msg->u.box.judge);
        break;
    case MSG_BOX_COUNTER:
        F(msg->u.box.beat);
        F(msg->u.box.judge);
        if (!c->writing)
            msg->u.box.action = BOX_COUNTER;
        break;
    case MSG_WELCOME:
        F(msg->u.welcome.player);
        F(msg->u.welcome.token);
        F(msg->u.welcome.reconnected);
        break;
    case MSG_READY:
    case MSG_RESUME:
        break;
    case MSG_LOBBY:
        F(msg->u.lobby.joined[0]);
        F(msg->u.lobby.joined[1]);
        F(msg->u.lobby.ready[0]);
        F(msg->u.lobby.ready[1]);
        break;
    case MSG_ROUND_START:
        F(msg->u.round.round_no);
        F(msg->u.round.kind);
        F(msg->u.round.seconds);
        F(msg->u.round.turn);
        break;
    case MSG_CHESS_RELAY:
        F(msg->u.relay.player);
        move_fields(c, &msg->u.relay.move);
        break;
    case MSG_CHESS_TURN:
        F(msg->u.turn.turn);
        F(msg->u.turn.timeout);
        F(msg->u.turn.seconds);
        break;
    case MSG_BOX_RESULT:
        F(msg->u.box_result.target);
        F(msg->u.box_result.beat);
        F(msg->u.box_result.kind);
        F(msg->u.box_result.damage);
        gauge_fields(c, msg->u.box_result.hp, msg->u.box_result.mp);
        F(msg->u.box_result.winner);
        break;
    case MSG_BOX_START:
        F(msg->u.box_start.round_no);
        F(msg->u.box_start.bpm);
        F(msg->u.box_start.start_in_ms);
        F(msg->u.box_start.first_beat);
        F(msg->u.box_start.end_beat);
        F(msg->u.box_start.first_attacker);
        F(msg->u.box_start.sudden);
        gauge_fields(c, msg->u.box_start.hp, msg->u.box_start.mp);
        break;
    case MSG_BOX_INCOMING:
        F(msg->u.incoming.attacker);
        F(msg->u.incoming.beat);
        F(msg->u.incoming.land_beat);
        F(msg->u.incoming.action);
        F(msg->u.incoming.judge);
        break;
    case MSG_GAUGE:
        gauge_fields(c, msg->u.gauge.hp, msg->u.gauge.mp);
        break;
    case MSG_PAUSE:
        F(msg->u.pause.missing);
        F(msg->u.pause.wait_seconds);
        break;
    case MSG_STATE:
        F(s->round_no);
        F(s->kind);
        F(s->remaining);
        F(s->turn);
        gauge_fields(c, s->hp, s->mp);
        F(s->paused);
        F(s->move_count);
        if (s->move_count > PROTO_MAX_MOVES)
            return -1;
        for (int i = 0; i < s->move_count; i++)
            move_fields(c, &s->moves[i]);
        break;
    case MSG_GAME_OVER:
        F(msg->u.over.winner);
        F(msg->u.over.reason);
        break;
    case MSG_ERROR:
        F(msg->u.error.code);
        break;
    default:
        return -1;
    }
    return c->failed ? -1 : 0;
}

int proto_encode(const Message *msg, uint8_t *buf, size_t cap)
{
    Codec c = { buf, PROTO_LEN_SIZE, cap, 1, 0 };
    uint32_t body_len;

    /* 쓸 때는 msg를 읽기만 하므로 const를 떼어도 된다 */
    if (cap < PROTO_LEN_SIZE || fields(&c, (Message *)msg) < 0)
        return -1;
    body_len = htonl((uint32_t)(c.pos - PROTO_LEN_SIZE));
    memcpy(buf, &body_len, PROTO_LEN_SIZE);
    return (int)c.pos;
}

int proto_decode(const uint8_t *body, size_t len, Message *msg)
{
    Codec c = { (uint8_t *)body, 0, len, 0, 0 };

    memset(msg, 0, sizeof(*msg));
    /* 필드가 모자라거나 남으면 잘못된 메시지 */
    return fields(&c, msg) < 0 || c.pos != len ? -1 : 0;
}
