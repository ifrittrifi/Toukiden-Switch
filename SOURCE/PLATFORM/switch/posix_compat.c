/* posix_compat.c — fungsi POSIX yang tidak ada di newlib/libnx.
   pread/pwrite: lseek + read/write di bawah satu kunci, lalu posisi file dikembalikan.
   Kunci hanya melindungi sesama pread/pwrite, bukan read/lseek lain pada fd yang sama. */
#include <sys/types.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static ssize_t at_offset(int fd, void *buf, size_t n, off_t off, int writing) {
    pthread_mutex_lock(&lock);
    ssize_t r = -1;
    off_t old = lseek(fd, 0, SEEK_CUR);
    if (old != (off_t)-1 && lseek(fd, off, SEEK_SET) != (off_t)-1) {
        r = writing ? write(fd, buf, n) : read(fd, buf, n);
        int e = errno;
        lseek(fd, old, SEEK_SET);
        errno = e;
    }
    pthread_mutex_unlock(&lock);
    return r;
}
ssize_t pread(int fd, void *buf, size_t n, off_t off) { return at_offset(fd, buf, n, off, 0); }
ssize_t pwrite(int fd, const void *buf, size_t n, off_t off) { return at_offset(fd, (void *)buf, n, off, 1); }
