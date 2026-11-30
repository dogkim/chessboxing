/*
 * 체스, 복싱 화면 코드는 소켓을 직접 다루지 않고 이 함수들만 쓴다.
 *
 * 사용 흐름
 *   NetClient nc;
 *   net_client_connect(&nc, "192.168.0.4", "7000", 0);   // 0 = 새 참가
 *   메인 루프의 select에 net_client_fd(&nc)를 키보드와 함께 넣는다.
 *   읽을 수 있으면:
 *       if (net_client_read(&nc) <= 0) → 서버와 끊김. net_client_reconnect 시도
 *       while (net_client_next(&nc, &msg) == 1) → msg.type에 따라 화면 갱신
 *   행동은 net_client_send_move / _box / _draw로 보낸다.
 *
 * 끊긴 소켓에 보내면 SIGPIPE가 오므로, 메인에서 signal(SIGPIPE, SIG_IGN)을 해 둔다.
 */
#ifndef NET_CLIENT_H
#define NET_CLIENT_H

#include <stdint.h>

#include "net.h"
#include "protocol.h"

typedef struct {
    int fd;           /* 연결 안 됐으면 -1 */
    int player;       /* WELCOME을 받기 전이면 -1 */
    uint32_t token;   /* 재접속에 쓰는 토큰. WELCOME을 받으면 채워진다 */
    NetBuf buf;
} NetClient;

void net_client_init(NetClient *nc);

/*
 * 서버에 연결하고 JOIN을 보낸다. token이 0이면 새 참가, 아니면 재접속.
 * 반환: 0 성공, -1 실패.
 */
int net_client_connect(NetClient *nc, const char *host, const char *port,
                       uint32_t token);

/* 끊긴 뒤 저장해 둔 토큰으로 다시 연결한다 */
int net_client_reconnect(NetClient *nc, const char *host, const char *port);

int net_client_fd(const NetClient *nc);

/* select가 읽을 수 있다고 하면 호출. 받은 바이트 수, 끊기면 0, 오류면 -1. */
int net_client_read(NetClient *nc);

/*
 * 받은 메시지를 하나 꺼낸다. 1 꺼냄, 0 없음, -1 형식 오류.
 * WELCOME이면 player와 token을 NetClient에 저장한 뒤 그대로 돌려준다.
 */
int net_client_next(NetClient *nc, Message *msg);

int net_client_send_move(NetClient *nc, uint8_t from, uint8_t to,
                         uint8_t promo, uint8_t captured);
/* type: MSG_BOX_THROW, MSG_BOX_DEFEND, MSG_BOX_COUNTER (COUNTER는 action을 보내지 않는다) */
int net_client_send_box(NetClient *nc, uint8_t type, uint32_t beat, uint8_t action,
                        uint8_t judge);
int net_client_send_ready(NetClient *nc);   /* 대기실에서 준비 완료 */

void net_client_close(NetClient *nc);

#endif
