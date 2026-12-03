/* guest_io.h — baca/tulis file lewat buffer host perantara.
   Di Switch, buffer yang diberikan ke layanan filesystem dikirim lewat IPC dan izin halamannya diubah selama
   panggilan; thread lain yang menulis halaman itu akan crash. Memori guest karena itu tidak diberikan langsung. */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

#define GUEST_IO_CHUNK (256u * 1024u)

/* Rata halaman dan berukuran halaman penuh: halaman yang ikut terkunci selama IPC tidak dipakai data lain. */
static inline unsigned char *guest_io_buffer(size_t n) {
    const size_t want = n < GUEST_IO_CHUNK ? (n ? n : 1) : GUEST_IO_CHUNK;
    return (unsigned char *)memalign(0x1000, (want + 0xFFF) & ~(size_t)0xFFF);
}

/* off >= 0: pread pada offset itu; off < 0: read dari posisi file */
static inline ssize_t guest_read(int fd, void *dst, size_t n, long long off) {
    unsigned char *tmp = guest_io_buffer(n);
    if (!tmp) { errno = ENOMEM; return -1; }
    size_t done = 0; ssize_t r = 0; int e = 0;
    while (done < n) {
        const size_t want = n - done < GUEST_IO_CHUNK ? n - done : GUEST_IO_CHUNK;
        r = off < 0 ? read(fd, tmp, want) : pread(fd, tmp, want, (off_t)(off + (long long)done));
        if (r <= 0) { e = errno; break; }
        memcpy((unsigned char *)dst + done, tmp, (size_t)r);
        done += (size_t)r;
        if ((size_t)r < want) break;
    }
    free(tmp);
    if (r < 0 && !done) { errno = e; return -1; }
    return (ssize_t)done;
}
static inline ssize_t guest_write(int fd, const void *src, size_t n) {
    unsigned char *tmp = guest_io_buffer(n);
    if (!tmp) { errno = ENOMEM; return -1; }
    size_t done = 0; ssize_t r = 0; int e = 0;
    while (done < n) {
        const size_t want = n - done < GUEST_IO_CHUNK ? n - done : GUEST_IO_CHUNK;
        memcpy(tmp, (const unsigned char *)src + done, want);
        r = write(fd, tmp, want);
        if (r <= 0) { e = errno; break; }
        done += (size_t)r;
        if ((size_t)r < want) break;
    }
    free(tmp);
    if (r < 0 && !done) { errno = e; return -1; }
    return (ssize_t)done;
}
/* mengembalikan jumlah byte yang terbaca */
static inline size_t guest_fread_bytes(void *dst, size_t n, FILE *f) {
    unsigned char *tmp = guest_io_buffer(n);
    if (!tmp) return 0;
    size_t done = 0;
    while (done < n) {
        const size_t want = n - done < GUEST_IO_CHUNK ? n - done : GUEST_IO_CHUNK;
        const size_t r = fread(tmp, 1, want, f);
        memcpy((unsigned char *)dst + done, tmp, r);
        done += r;
        if (r < want) break;
    }
    free(tmp);
    return done;
}
