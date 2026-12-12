/* SPDX-License-Identifier: Apache-2.0 */
/* flood: low-priority writer that saturates /pps for the priority demo (T-PRIO-001).
 * Usage: flood SECONDS [PRIO [SIZE]]   (defaults: 10 s, priority 8, 4096 bytes)
 * Writes one non-persistent attribute of SIZE bytes to /pps/demo/flood/bulk in a loop, with no pause,
 * for SECONDS (CLOCK_MONOTONIC), at SCHED_RR PRIO. Prints the write count, failures and the slowest write. */
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static long long now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

int main(int argc, char **argv)
{
    long secs = argc > 1 ? atol(argv[1]) : 10, size = argc > 3 ? atol(argv[3]) : 4096;
    long writes = 0, failed = 0;
    long long end, max_us = 0;
    struct sched_param sp;
    char *buf;
    int fd, n;

    memset(&sp, 0, sizeof sp);
    sp.sched_priority = argc > 2 ? atoi(argv[2]) : 8;
    if (sched_setscheduler(0, SCHED_RR, &sp) != 0)
        perror("flood: sched_setscheduler");
    if (size < 32 || size > 60000) {
        fprintf(stderr, "flood: SIZE must be 32 to 60000\n");
        return 2;
    }
    mkdir("/pps/demo", 0755);
    mkdir("/pps/demo/flood", 0755);
    fd = open("/pps/demo/flood/bulk", O_WRONLY | O_CREAT, 0666);
    if (fd < 0) {
        perror("flood: open");
        return 1;
    }
    buf = malloc((size_t)size + 1);
    if (!buf)
        return 1;
    end = now_ns() + (long long)secs * 1000000000LL;
    for (long i = 0; now_ns() < end; i++) {
        long long t0, us;

        n = snprintf(buf, 32, "[n]payload::");
        memset(buf + n, 'a' + (int)(i % 26), (size_t)(size - n - 1));
        buf[size - 1] = '\n';
        t0 = now_ns();
        if (write(fd, buf, (size_t)size) != size)
            failed++;
        else
            writes++;
        us = (now_ns() - t0) / 1000;
        if (us > max_us)
            max_us = us;
    }
    printf("flood: writes %ld failed %ld size %ld max_write_us %lld\n", writes, failed, size, max_us);
    return failed ? 1 : 0;
}
