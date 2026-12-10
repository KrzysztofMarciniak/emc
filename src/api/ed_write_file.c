#include "core.h"

/* write n bytes to path atomically: temp file in the same directory, fsync,
 * rename, fsync the directory. the old file is untouched if anything fails;
 * an existing file keeps its permissions. 0 = ok, -1 = failed with a message
 * in err. touches no editor state, so it may run in an ed_thread worker. */
int ed_write_file(const char* path, const char* data, int n, char* err,
                  int errsz) {
        return write_atomic(path, data, n < 0 ? 0 : (size_t)n, 0666, err,
                            errsz);
}
