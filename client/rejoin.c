#include "rejoin.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/types.h>
#include <unistd.h>

#define HOST_CAP 256
#define PORT_CAP 32
#define TTY_CAP 64
#define LINE_CAP (HOST_CAP + PORT_CAP + TTY_CAP + 32)   /* "호스트 포트 토큰 pid 터미널\n" 한 줄의 최대 길이 */
#define FILE_CAP (LINE_CAP * (REJOIN_MAX + 1))

typedef struct {
    char host[HOST_CAP], port[PORT_CAP], tty[TTY_CAP];
    uint32_t token;
    long pid;           /* 토큰을 받은 게임 프로세스. 0이면 모름 (끝난 것으로 본다) */
} Entry;

/* 파일의 한 칸으로 쓸 수 있는 이름인지 (비어 있지 않고, 짧고, 공백이 없음) */
static int valid_name(const char *s, size_t cap)
{
    size_t n = strlen(s);

    if (n == 0 || n >= cap)
        return 0;
    return strpbrk(s, " \t\r\n") == NULL;
}

/* 이 게임을 띄운 터미널 (/dev/pts/3 등). 터미널이 아니면 "-" */
static void my_tty(char out[TTY_CAP])
{
    const char *name = ttyname(STDIN_FILENO);

    if (!name || !valid_name(name, TTY_CAP))
        name = "-";
    snprintf(out, TTY_CAP, "%s", name);
}

/* pid 프로세스가 아직 실행 중인지. 나 자신은 아직 아무것도 남기지 않은 것으로 본다 */
static int owner_alive(long pid)
{
    if (pid <= 0 || pid == (long)getpid())   /* kill(0, …)은 프로세스 그룹 전체라서 걸러 낸다 */
        return 0;
    return kill((pid_t)pid, 0) == 0 || errno == EPERM;
}

static int same_slot(const Entry *e, const char *host, const char *port, uint32_t token)
{
    return e->token == token && strcmp(e->host, host) == 0 && strcmp(e->port, port) == 0;
}

/*
 * 파일을 열고 잠근다. flags에 O_CREAT가 없고 파일이 없으면 -2 (오류 아님), 실패는 -1.
 * 잠금을 지원하지 않는 파일 시스템(WSL의 /mnt/c, 가상 머신 공유 폴더 등)이면 잠그지 않고 쓴다.
 * 두 게임이 같은 순간에 고치는 일은 드물고, 토큰을 못 남겨 재접속이 안 되는 것보다 낫다.
 */
static int open_locked(int flags, int lock)
{
    int fd = open(REJOIN_FILE, flags, 0600);

    if (fd < 0)
        return (errno == ENOENT && !(flags & O_CREAT)) ? -2 : -1;
    while (flock(fd, lock) < 0 && errno == EINTR)
        ;
    return fd;
}

/*
 * 파일의 줄을 오래된 것부터 entries에 담는다. REJOIN_MAX보다 많으면 최근 것만 남긴다.
 * 형식이 틀린 줄은 건너뛰고, 예전 형식 "호스트 포트 토큰"은 주인을 모르는 줄로 읽는다.
 * 담은 개수, 실패 -1
 */
static int read_entries(int fd, Entry entries[REJOIN_MAX])
{
    char buf[FILE_CAP + 1];
    char *line, *nl;
    size_t len = 0;
    int n = 0;

    while (len < FILE_CAP) {
        ssize_t r = read(fd, buf + len, FILE_CAP - len);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (r == 0)
            break;
        len += (size_t)r;
    }
    buf[len] = '\0';

    for (line = buf; (nl = strchr(line, '\n')) != NULL; line = nl + 1) {   /* 끝이 잘린 줄은 버린다 */
        Entry e;
        unsigned long value;
        int got;

        *nl = '\0';
        memset(&e, 0, sizeof(e));
        got = sscanf(line, "%255s %31s %lu %ld %63s", e.host, e.port, &value, &e.pid, e.tty);
        if (got < 3 || value == 0 || value > UINT32_MAX)
            continue;
        if (got < 5) {
            e.pid = 0;
            snprintf(e.tty, sizeof(e.tty), "-");
        }
        e.token = (uint32_t)value;
        if (n == REJOIN_MAX) {
            memmove(&entries[0], &entries[1], sizeof(Entry) * (REJOIN_MAX - 1));
            n--;
        }
        entries[n++] = e;
    }
    return n;
}

/* 파일 내용을 entries로 바꾼다 */
static int write_entries(int fd, const Entry *entries, int n)
{
    char buf[FILE_CAP];
    size_t len = 0, sent = 0;
    int i;

    for (i = 0; i < n; i++) {
        int k = snprintf(buf + len, sizeof(buf) - len, "%s %s %u %ld %s\n", entries[i].host,
                         entries[i].port, (unsigned)entries[i].token, entries[i].pid,
                         entries[i].tty);
        if (k < 0 || (size_t)k >= sizeof(buf) - len)
            return -1;
        len += (size_t)k;
    }
    if (ftruncate(fd, 0) < 0 || lseek(fd, 0, SEEK_SET) < 0)
        return -1;
    while (sent < len) {
        ssize_t w = write(fd, buf + sent, len - sent);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        sent += (size_t)w;
    }
    return 0;
}

int rejoin_load(const char *host, const char *port, uint32_t tokens[REJOIN_MAX])
{
    Entry entries[REJOIN_MAX];
    char tty[TTY_CAP];
    int fd, n, i, pass, count = 0;

    if (!valid_name(host, HOST_CAP) || !valid_name(port, PORT_CAP))
        return 0;
    fd = open_locked(O_RDONLY, LOCK_SH);
    if (fd == -2)
        return 0;
    if (fd < 0)
        return -1;
    n = read_entries(fd, entries);
    close(fd);
    if (n < 0)
        return -1;

    /* 0: 같은 터미널에서 띄웠던 것, 1: 나머지. 각각 최근 것부터 */
    my_tty(tty);
    for (pass = 0; pass < 2; pass++) {
        for (i = n - 1; i >= 0; i--) {
            const Entry *e = &entries[i];
            int same_tty = strcmp(tty, "-") != 0 && strcmp(e->tty, tty) == 0;

            if (same_tty != (pass == 0) || strcmp(e->host, host) != 0 ||
                strcmp(e->port, port) != 0 || owner_alive(e->pid))
                continue;
            tokens[count++] = e->token;
        }
    }
    return count;
}

int rejoin_save(const char *host, const char *port, uint32_t token)
{
    Entry entries[REJOIN_MAX];
    int fd, n, i, kept = 0, rc;

    if (token == 0 || !valid_name(host, HOST_CAP) || !valid_name(port, PORT_CAP))
        return 0;
    fd = open_locked(O_RDWR | O_CREAT, LOCK_EX);
    if (fd < 0)
        return -1;
    n = read_entries(fd, entries);
    if (n < 0) {
        close(fd);
        return -1;
    }
    /* 이 프로세스가 전에 남긴 줄과, 다시 켜서 가져온 같은 토큰의 줄은 지운다 */
    for (i = 0; i < n; i++) {
        if (entries[i].pid == (long)getpid() || same_slot(&entries[i], host, port, token))
            continue;
        entries[kept++] = entries[i];
    }
    if (kept == REJOIN_MAX) {
        memmove(&entries[0], &entries[1], sizeof(Entry) * (REJOIN_MAX - 1));
        kept--;
    }
    snprintf(entries[kept].host, HOST_CAP, "%s", host);
    snprintf(entries[kept].port, PORT_CAP, "%s", port);
    entries[kept].token = token;
    entries[kept].pid = (long)getpid();
    my_tty(entries[kept].tty);
    rc = write_entries(fd, entries, kept + 1);
    close(fd);
    return rc;
}

int rejoin_forget(const char *host, const char *port, uint32_t token)
{
    Entry entries[REJOIN_MAX];
    int fd, n, i, kept = 0, rc = 0;

    fd = open_locked(O_RDWR, LOCK_EX);
    if (fd == -2)
        return 0;   /* 지울 파일이 없음 */
    if (fd < 0)
        return -1;
    n = read_entries(fd, entries);
    if (n < 0) {
        close(fd);
        return -1;
    }
    for (i = 0; i < n; i++) {
        if (!same_slot(&entries[i], host, port, token))
            entries[kept++] = entries[i];
    }
    if (kept != n)
        rc = write_entries(fd, entries, kept);
    close(fd);
    return rc;
}
