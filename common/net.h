/*
 * TCP는 바이트 흐름이라 메시지 경계를 지켜 주지 않는다.
 * recv 한 번에 메시지 반쪽이 오거나 두 개가 붙어서 올 수 있으므로
 * NetBuf에 모아 두었다가 [길이][본문]이 다 모이면 하나씩 꺼낸다.
 */
#ifndef NET_H
#define NET_H

#include <stddef.h>
#include <stdint.h>

#include "protocol.h"

typedef struct {
    uint8_t data[2 * (PROTO_LEN_SIZE + PROTO_MAX_BODY)];
    size_t len;
} NetBuf;

void net_buf_reset(NetBuf *nb);

/*
 * 접속한 TCP 소켓을 게임용으로 설정한다.
 *   TCP_NODELAY: 작은 메시지를 모아 보내느라 생기는 지연(Nagle)을 끈다. 비트 판정이 늦지 않게.
 *   SO_SNDTIMEO: 상대가 받지 않아 send가 오래 막히면 send_timeout_ms 뒤 실패하게 한다.
 * 실패해도 게임은 돌아가므로 반환값은 보지 않는다.
 */
void net_tune_socket(int fd, int send_timeout_ms);

/* Linux에서는 close가 EINTR로 실패해도 fd는 이미 닫혔으므로 다시 부르지 않는다 */
void net_close(int fd);

/*
 * fd에서 한 번 recv해서 nb 뒤에 붙인다.
 * 반환: 받은 바이트 수(>0), 상대가 연결을 닫으면 0, 오류면 -1.
 */
int net_fill(int fd, NetBuf *nb);

/*
 * nb에서 완성된 메시지 하나를 꺼낸다.
 * 반환: 1 꺼냄, 0 아직 덜 옴, -1 형식 오류(연결을 끊어야 함).
 */
int net_next(NetBuf *nb, Message *msg);

/*
 * msg를 직렬화해서 끝까지 보낸다. send가 일부만 보내면 나머지를 다시 보낸다.
 * 반환: 0 성공, -1 실패(끊긴 소켓이면 errno == EPIPE,
 *       SO_SNDTIMEO 시간 안에 못 보내면 EAGAIN).
 * 끊긴 소켓에 보낼 때 프로세스가 죽지 않도록 SIGPIPE를 무시해 두어야 한다.
 */
int net_send(int fd, const Message *msg);

#endif
