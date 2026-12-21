#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/aio_abi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
enum { B = 206 * 4096, Q = 64 };
static long ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000L + t.tv_nsec;
}
int main(void) {
    char name[] = "probeXXXXXX";
    int w = mkstemp(name);
    assert(w >= 0);
    int fd = open(name, O_RDONLY | O_DIRECT);
    assert(!unlink(name));
    assert(fd >= 0 && (fcntl(fd,F_GETFL) & O_DIRECT));
    unsigned char *buf;
    assert(!posix_memalign((void **)&buf, 4096, B * Q + 4096));
    memset(buf, 0xa5, B * Q + 4096);
    for (int i = 0; i < 32; i++)
        assert(write(w, buf, B) == B);
    assert(write(w, buf, B - 512) == B - 512 && !fsync(w));
    close(w);
    aio_context_t ctx = 0;
    assert(!syscall(__NR_io_setup, Q, &ctx));
    printf("page=%ld direct=%d setup=%d destroy=%d submit=%d getevents=%d\n", sysconf(_SC_PAGESIZE),
           !!(fcntl(fd, F_GETFL) & O_DIRECT), __NR_io_setup, __NR_io_destroy, __NR_io_submit,
           __NR_io_getevents);
    struct iocb cb[Q], *list[Q];
    struct io_event ev[Q];
    struct timespec zero = {0};
    int pending = 0, partial = 0;
    long submit = 0, total = 0, maximum = 0;
    for (int r = 0; r < 64; r++) {
        for (int i = 0; i < Q; i++) {
            cb[i] = (struct iocb){.aio_fildes = fd,
                                  .aio_lio_opcode = IOCB_CMD_PREAD,
                                  .aio_buf = (uintptr_t)(buf + i * B),
                                  .aio_nbytes = B,
                                  .aio_offset = ((r * Q + i) * 13 % 32) * B};
            list[i] = cb + i;
        }
        long start = ns();
        assert(syscall(__NR_io_submit, ctx, Q, list) == Q);
        long span = ns() - start;
        submit += span;
        if (span > maximum)
            maximum = span;
        int n = syscall(__NR_io_getevents, ctx, 0, Q, ev, &zero);
        assert(n >= 0);
        partial += n < Q;
        pending += Q - n;
        if (n < Q)
            assert(syscall(__NR_io_getevents, ctx, Q - n, Q - n, ev + n, NULL) == Q - n);
        total += ns() - start;
        for (int i = 0; i < Q; i++)
            assert(ev[i].res == B && !ev[i].res2);
    }
    printf("QD64 waves=64 pending_waves=%d outstanding_at_first_poll=%d/4096 submit_mean_us=%.1f "
           "max_us=%.1f wave_mean_us=%.1f\n",
           partial, pending, submit / 64000., maximum / 1000., total / 64000.);
    int d[] = {1, 512, 1024, 2048, 4096};
    for (int k = 0; k < 16; k++) {
        int delta = d[k % 5], a = k < 5 ? delta : 0,
            o = k == 15      ? 32 * B
                : k / 5 == 1 ? delta
                             : 0,
            len = k / 5 == 2 ? delta
                  : k == 15  ? B
                             : 4096;
        cb[0] = (struct iocb){.aio_fildes = fd,
                              .aio_lio_opcode = IOCB_CMD_PREAD,
                              .aio_buf = (uintptr_t)(buf + a),
                              .aio_nbytes = len,
                              .aio_offset = o};
        int rc = syscall(__NR_io_submit, ctx, 1, list);
        int err = rc < 0 ? errno : 0;
        if (rc == 1)
            assert(syscall(__NR_io_getevents, ctx, 1, 1, ev, NULL) == 1);
        printf("buf+%d off=%d len=%d submit=%d errno=%d res=%ld\n", a, o, len, rc, err,
               rc == 1 ? (long)ev->res : 0);
    }
    assert(!syscall(__NR_io_destroy, ctx));
    close(fd);
    free(buf);
}
