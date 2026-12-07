/* gauge: high-priority publisher and subscriber of /pps/demo/gauge/speed.
 *   gauge pub COUNT [PRIO]   writes speed:n:K for K = 1..COUNT, 100 per second, at SCHED_RR PRIO (default 21)
 *   gauge sub COUNT [PRIO]   waits on speed?wait,delta and prints how many distinct values it saw
 * Plain open/read/write/poll on /pps. */
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void set_prio(int p)
{
    struct sched_param sp;

    memset(&sp, 0, sizeof sp);
    sp.sched_priority = p;
    if (sched_setscheduler(0, SCHED_RR, &sp) != 0)
        perror("gauge: sched_setscheduler");
}

int main(int argc, char **argv)
{
    long count;

    if (argc < 3) {
        fprintf(stderr, "usage: gauge pub|sub COUNT [PRIO]\n");
        return 2;
    }
    count = atol(argv[2]);
    set_prio(argc > 3 ? atoi(argv[3]) : 21);
    mkdir("/pps/demo", 0755);
    mkdir("/pps/demo/gauge", 0755);
    if (!strcmp(argv[1], "pub")) {
        int fd = open("/pps/demo/gauge/speed", O_WRONLY | O_CREAT, 0666);

        for (long k = 1; k <= count; k++) {
            char buf[64];
            int n = snprintf(buf, sizeof buf, "speed:n:%ld\n", k);

            if (write(fd, buf, (size_t)n) != n)
                perror("gauge: write");
            usleep(10000);
        }
        return 0;
    } else {
        long seen = 0, last = 0;
        int fd;

        close(open("/pps/demo/gauge/speed", O_WRONLY | O_CREAT, 0666));
        fd = open("/pps/demo/gauge/speed?wait,delta", O_RDONLY);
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
                for (s = strstr(buf, "speed:n:"); s; s = strstr(s + 8, "speed:n:")) {
                    last = atol(s + 8);
                    seen++;
                }
            }
        }
        printf("gauge sub: saw %ld updates, last value %ld of %ld\n", seen, last, count);
        return 0;
    }
}
