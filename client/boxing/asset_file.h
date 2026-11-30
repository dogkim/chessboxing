#ifndef ASSET_FILE_H
#define ASSET_FILE_H

#include <stddef.h>

/*
 * assets/ 파일을 읽는 공용 도우미. sprite_file, wav가 같이 쓴다.
 * 실패하면 err에 "경로: ..." 한 줄만 남긴다.
 */

char *asset_read(const char *path, size_t *len, char *err, size_t errlen);

#endif
