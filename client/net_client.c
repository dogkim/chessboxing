#include "net_client.h"

#include <errno.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#define NET_CLIENT_SEND_TIMEOUT_MS 2000

void net_client_init(NetClient *nc)
{
    nc->fd = -1;
    nc->player = -1;
    nc->token = 0;
    net_buf_reset(&nc->buf);
}

int net_client_connect(NetClient *nc, const char *host, const char *port,
                       uint32_t token)
{
    struct addrinfo hints, *res, *ai;
    Message m;
    int rc, fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    rc = getaddrinfo(host, port, &hints, &res);
    if (rc != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rc));
        return -1;
    }
    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        {
            int saved = errno;   /* 아래 perror("connect")가 connect의 오류를 보이게 */
            net_close(fd);
            errno = saved;
        }
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        perror("connect");
        return -1;
    }

    net_tune_socket(fd, NET_CLIENT_SEND_TIMEOUT_MS);
    net_client_close(nc);
    nc->fd = fd;
    net_buf_reset(&nc->buf);
    if (token)
        nc->token = token;
    memset(&m, 0, sizeof(m));
    m.type = MSG_JOIN;
    m.u.join.token = token;
    if (net_send(nc->fd, &m) < 0) {
        perror("send JOIN");
        net_client_close(nc);
        return -1;
    }
    return 0;
}

int net_client_reconnect(NetClient *nc, const char *host, const char *port)
{
    if (nc->token == 0)
        return -1;
    return net_client_connect(nc, host, port, nc->token);
}

int net_client_fd(const NetClient *nc)
{
    return nc->fd;
}

int net_client_read(NetClient *nc)
{
    if (nc->fd < 0)
        return -1;
    return net_fill(nc->fd, &nc->buf);
}

int net_client_next(NetClient *nc, Message *msg)
{
    int r = net_next(&nc->buf, msg);

    if (r == 1 && msg->type == MSG_WELCOME) {
        nc->player = msg->u.welcome.player;
        nc->token = msg->u.welcome.token;
    }
    return r;
}

static int send_msg(NetClient *nc, const Message *m)
{
    if (nc->fd < 0)
        return -1;
    return net_send(nc->fd, m);
}

int net_client_send_move(NetClient *nc, uint8_t from, uint8_t to,
                         uint8_t promo, uint8_t captured)
{
    Message m;
    memset(&m, 0, sizeof(m));
    m.type = MSG_CHESS_MOVE;
    m.u.move.from = from;
    m.u.move.to = to;
    m.u.move.promo = promo;
    m.u.move.captured = captured;
    return send_msg(nc, &m);
}

int net_client_send_box(NetClient *nc, uint8_t type, uint32_t beat, uint8_t action,
                        uint8_t judge)
{
    Message m;
    memset(&m, 0, sizeof(m));
    m.type = type;
    m.u.box.beat = beat;
    m.u.box.action = action;
    m.u.box.judge = judge;
    return send_msg(nc, &m);
}

int net_client_send_ready(NetClient *nc)
{
    Message m;
    memset(&m, 0, sizeof(m));
    m.type = MSG_READY;
    return send_msg(nc, &m);
}

void net_client_close(NetClient *nc)
{
    if (nc->fd >= 0) {
        net_close(nc->fd);
        nc->fd = -1;
    }
    net_buf_reset(&nc->buf);
}
