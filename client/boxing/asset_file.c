#include "asset_file.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * 파일을 open/fstat/read/close로 통째로 읽어 새로 할당한 버퍼로 돌려준다 (끝에 NUL을 붙인다).
 * 다 쓰면 free한다. 실패하면 NULL이고 err에 "경로: ..." 한 줄을 넣는다.
 */
char *asset_read(const char *path, size_t *len, char *err, size_t errlen) {
    struct stat st;
    char *buf = NULL;
    size_t size = 0, n = 0;
    ssize_t r = 0;
    int fd = open(path, O_RDONLY);

    if (fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
        size = (size_t)st.st_size;
        buf = malloc(size + 1);
    }
    while (buf && n < size && (r = read(fd, buf + n, size - n)) != 0) {
        if (r > 0)
            n += (size_t)r;
        else if (errno != EINTR)
            break;
    }
    if (fd >= 0)
        close(fd);
    if (!buf || r < 0) {
        free(buf);
        snprintf(err, errlen, "%s: 파일을 읽을 수 없습니다", path);
        return NULL;
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}
