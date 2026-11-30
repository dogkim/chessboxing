#include "net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

void net_buf_reset(NetBuf *nb)
{
    nb->len = 0;
}

void net_tune_socket(int fd, int send_timeout_ms)
{
    int one = 1;
    struct timeval tv;

    (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    tv.tv_sec = send_timeout_ms / 1000;
    tv.tv_usec = (send_timeout_ms % 1000) * 1000;
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

void net_close(int fd)
{
    if (fd >= 0)
        (void)close(fd);
}

int net_fill(int fd, NetBuf *nb)
{
    ssize_t n;

    if (nb->len >= sizeof(nb->data)) {
        errno = ENOBUFS;
        return -1;
    }
    do {
        n = recv(fd, nb->data + nb->len, sizeof(nb->data) - nb->len, 0);
    } while (n < 0 && errno == EINTR);

    if (n > 0)
        nb->len += (size_t)n;
    return (int)n;
}

int net_next(NetBuf *nb, Message *msg)
{
    uint32_t body_len;
    size_t total;

    if (nb->len < PROTO_LEN_SIZE)
        return 0;

    memcpy(&body_len, nb->data, PROTO_LEN_SIZE);
    body_len = ntohl(body_len);
    if (body_len == 0 || body_len > PROTO_MAX_BODY)
        return -1;

    total = PROTO_LEN_SIZE + body_len;
    if (nb->len < total)
        return 0;

    if (proto_decode(nb->data + PROTO_LEN_SIZE, body_len, msg) < 0)
        return -1;

    memmove(nb->data, nb->data + total, nb->len - total);
    nb->len -= total;
    return 1;
}

int net_send(int fd, const Message *msg)
{
    uint8_t buf[PROTO_LEN_SIZE + PROTO_MAX_BODY];
    int len = proto_encode(msg, buf, sizeof(buf));
    size_t sent = 0;

    if (len < 0) {
        errno = EINVAL;
        return -1;
    }
    while (sent < (size_t)len) {
        ssize_t n = send(fd, buf + sent, (size_t)len - sent, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}
