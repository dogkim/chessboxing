/*
 * 게임을 껐다 켜도(Ctrl+C, 창 닫기, 비정상 종료) 하던 경기로 돌아갈 수 있게
 * 서버가 준 재접속 토큰을 파일에 남겨 둔다.
 *
 *   파일: 게임을 실행하는 폴더(저장소 루트)의 .chessboxing_tokens
 *   게임 하나(프로세스)마다 한 줄 "호스트 포트 토큰 pid 터미널"을 남긴다.
 *   한 PC에서 클라이언트 둘을 띄워도 줄이 따로라서 어느 쪽을 껐다 켜도 돌아간다.
 *   flock으로 두 프로세스가 동시에 고치지 않게 한다 (잠금을 지원하지 않는 폴더면 잠그지 않고 쓴다).
 *
 * 다시 켜면 주인 프로세스가 이미 끝난 줄의 토큰만 시도한다 (아직 실행 중인 다른 게임의
 * 토큰은 건드리지 않는다). 같은 터미널에서 띄웠던 것, 최근 것부터 시도한다.
 * 토큰은 서버에서 끊긴 자리에만 맞으므로, 다른 사람이 붙어 있는 자리의 토큰을
 * 시도해도 BAD_TOKEN으로 거절될 뿐 그 사람에게는 영향이 없다.
 */
#ifndef REJOIN_H
#define REJOIN_H

#include <stdint.h>

#define REJOIN_FILE ".chessboxing_tokens"
#define REJOIN_MAX 8   /* 파일에 남기는 줄 수. 넘으면 오래된 줄부터 지운다 */

/*
 * host:port로 남긴 토큰 중 주인 프로세스가 끝난 것을 시도할 순서대로 tokens에 담는다.
 * 담은 개수 (파일이 없으면 0), 실패하면 -1
 */
int rejoin_load(const char *host, const char *port, uint32_t tokens[REJOIN_MAX]);

/* 이 프로세스가 받은 토큰을 남긴다 (이 프로세스가 전에 남긴 줄은 바꾼다). 성공 0, 실패 -1 (조용히) */
int rejoin_save(const char *host, const char *port, uint32_t token);

/* 이 토큰의 줄을 지운다. 끝난 경기용. 성공 0, 실패 -1 (조용히) */
int rejoin_forget(const char *host, const char *port, uint32_t token);

#endif
