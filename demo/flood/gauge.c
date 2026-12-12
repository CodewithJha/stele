/* SPDX-License-Identifier: Apache-2.0 */
/* gauge: publisher and subscriber of /pps/demo/gauge/speed for the priority demo (T-PRIO-001).
 *   gauge pub COUNT [PRIO]        writes kph:n:V and seq:n:K for K = 1..COUNT, one write every 10 ms
 *                                 (absolute timer, so a late write does not shift later ones), at SCHED_RR PRIO
 *   gauge sub COUNT [PRIO [CSV]]  waits on speed?wait,delta until seq COUNT arrives or 3 s pass without an update;
 *                                 counts updates, sequence gaps and arrivals more than 20 ms after the previous one
 * Both modes print one "gauge ..." result line on stdout. With CSV, sub writes one row per received update.
 * Times come from CLOCK_MONOTONIC in the process that prints them. Plain open/read/write/poll on /pps. */
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PERIOD_NS 10000000L
#define DEADLINE_US 20000L

static long long now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void set_prio(int p)
{
    struct sched_param sp;

    memset(&sp, 0, sizeof sp);
    sp.sched_priority = p;
    if (sched_setscheduler(0, SCHED_RR, &sp) != 0)
        perror("gauge: sched_setscheduler");
}

static int run_pub(long count)
{
    int fd = open("/pps/demo/gauge/speed", O_WRONLY | O_CREAT, 0666);
    long written = 0, failed = 0, slow = 0, late = 0;
    long long next, max_write_us = 0, max_late_us = 0;

    if (fd < 0) {
        perror("gauge: open");
        return 1;
    }
    next = now_ns();
    for (long k = 1; k <= count; k++) {
        char buf[64];
        long long t0, t1, wait_us;
        struct timespec ts;
        int n = snprintf(buf, sizeof buf, "kph:n:%ld\nseq:n:%ld\n", 30 + k % 90, k);

        next += PERIOD_NS;
        ts.tv_sec = next / 1000000000LL;
        ts.tv_nsec = next % 1000000000LL;
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
        t0 = now_ns();
        wait_us = (t0 - next) / 1000;
        if (wait_us > max_late_us)
            max_late_us = wait_us;
        if (wait_us > DEADLINE_US)
            late++;
        if (write(fd, buf, (size_t)n) != n) {
            failed++;
            continue;
        }
        t1 = now_ns();
        written++;
        if ((t1 - t0) / 1000 > max_write_us)
            max_write_us = (t1 - t0) / 1000;
        if ((t1 - t0) / 1000 > DEADLINE_US)
            slow++;
    }
    printf("gauge pub: written %ld failed %ld slow_writes %ld late_wakeups %ld max_write_us %lld max_wakeup_late_us %lld\n",
           written, failed, slow, late, max_write_us, max_late_us);
    return failed ? 1 : 0;
}

static int run_sub(long count, const char *csv)
{
    long updates = 0, missed = 0, late = 0, last = 0;
    long long first = 0, prev = 0, max_gap_us = 0;
    FILE *cf = csv ? fopen(csv, "w") : NULL;
    int fd;

    close(open("/pps/demo/gauge/speed", O_WRONLY | O_CREAT, 0666));
    fd = open("/pps/demo/gauge/speed?wait,delta", O_RDONLY);
    if (fd < 0) {
        perror("gauge: open");
        return 1;
    }
    if (cf)
        fprintf(cf, "seq,t_us,gap_us\n");
    while (last < count) {
        struct pollfd p = {fd, POLLIN, 0};
        char buf[4096];
        ssize_t r;

        if (poll(&p, 1, 3000) <= 0)
            break;
        r = read(fd, buf, sizeof buf - 1);
        if (r > 0) {
            char *s;

            buf[r] = 0;
            s = strstr(buf, "seq:n:");
            if (s) {
                long long t = now_ns(), gap_us = 0;
                long seq = atol(s + 6);

                if (!first)
                    first = t;
                if (prev) {
                    gap_us = (t - prev) / 1000;
                    if (gap_us > max_gap_us)
                        max_gap_us = gap_us;
                    if (gap_us > DEADLINE_US)
                        late++;
                }
                if (seq > last + 1 && last > 0)
                    missed += seq - last - 1;
                else if (seq <= last && last > 0)
                    missed++;
                if (cf)
                    fprintf(cf, "%ld,%lld,%lld\n", seq, (t - first) / 1000, gap_us);
                prev = t;
                last = seq;
                updates++;
            }
        }
    }
    if (cf)
        fclose(cf);
    printf("gauge sub: updates %ld missed %ld late %ld max_gap_us %lld last %ld of %ld\n", updates, missed, late,
           max_gap_us, last, count);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: gauge pub|sub COUNT [PRIO [CSV]]\n");
        return 2;
    }
    set_prio(argc > 3 ? atoi(argv[3]) : 21);
    mkdir("/pps/demo", 0755);
    mkdir("/pps/demo/gauge", 0755);
    if (!strcmp(argv[1], "pub"))
        return run_pub(atol(argv[2]));
    if (!strcmp(argv[1], "sub"))
        return run_sub(atol(argv[2]), argc > 4 ? argv[4] : NULL);
    fprintf(stderr, "usage: gauge pub|sub COUNT [PRIO [CSV]]\n");
    return 2;
}
