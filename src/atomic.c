/* atomic.c - write files so they are never half written, and notice when a
 * file changed on disk behind the editor's back. no editor state is used
 * (except in file_stamp/file_changed, which take a Buffer): write_atomic is
 * safe on a worker thread. */
#include "core.h"

static void fail(char* err, int errsz, const char* what, const char* path) {
        if (err && errsz > 0)
                snprintf(err, (size_t)errsz, "%s %s: %s", what, path,
                         strerror(errno));
}

/* write data to path via a temp file in the same directory: write, fsync,
 * rename over the target, fsync the directory. the target is untouched if
 * anything fails. an existing file keeps its permissions; a new one gets
 * newmode (minus umask). symlinks are followed, not replaced. */
int write_atomic(const char* path, const char* data, size_t n, int newmode,
                 char* err, int errsz) {
        static int seq;
        char real[4096], tmp[4200], dir[4096], *sl;
        struct stat st;
        int fd, dfd, have_st, r;
        size_t off = 0;

        if (!realpath(path, real))
                snprintf(real, sizeof real, "%s", path); /* new file */
        have_st = stat(real, &st) == 0;
        snprintf(tmp, sizeof tmp, "%s.emc-tmp.%d.%d", real, (int)getpid(),
                 ++seq);
        fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, newmode);
        if (fd < 0) {
                fail(err, errsz, "cannot create temp file for", real);
                return -1;
        }
        while (off < n) {
                r = (int)write(fd, data + off,
                               n - off > (1u << 20) ? (1u << 20) : n - off);
                if (r < 0 && errno == EINTR) continue;
                if (r <= 0) {
                        fail(err, errsz, "write error on", real);
                        goto bad;
                }
                off += (size_t)r;
        }
        if (have_st) {
                if (fchmod(fd, st.st_mode & 07777) < 0) { /* best effort */
                }
                if (fchown(fd, st.st_uid, st.st_gid) <
                    0) { /* only root can; fine */
                }
        }
        if (fsync(fd) < 0) {
                fail(err, errsz, "fsync failed for", real);
                goto bad;
        }
        if (close(fd) < 0) {
                fd = -1;
                fail(err, errsz, "close failed for", real);
                goto bad;
        }
        fd = -1;
        if (rename(tmp, real) < 0) {
                fail(err, errsz, "cannot replace", real);
                goto bad;
        }
        snprintf(dir, sizeof dir, "%s", real);
        sl = strrchr(dir, '/');
        if (sl) {
                if (sl == dir)
                        sl[1] = 0;
                else
                        *sl = 0;
        } else
                strcpy(dir, ".");
        dfd = open(dir, O_RDONLY);
        if (dfd >= 0) {
                if (fsync(dfd) <
                    0) { /* the rename is done; durability is best effort */
                }
                close(dfd);
        }
        return 0;
bad:
        if (fd >= 0) close(fd);
        unlink(tmp);
        return -1;
}

void file_stamp(Buffer* b) {
        struct stat st;
        b->stamped = 0;
        if (!b->fname[0] || stat(b->fname, &st) != 0) return;
        b->fmtime  = (long)st.st_mtime;
        b->fsize   = (long)st.st_size;
        b->fino    = (long)st.st_ino;
        b->stamped = 1;
}

/* the file differs from what the buffer last read or wrote. a file that did
 * not exist then and does now counts; a deleted one does not */
int file_changed(Buffer* b) {
        struct stat st;
        if (!b->fname[0] || stat(b->fname, &st) != 0) return 0;
        if (!b->stamped) return 1;
        return b->fmtime != (long)st.st_mtime || b->fsize != (long)st.st_size ||
               b->fino != (long)st.st_ino;
}
