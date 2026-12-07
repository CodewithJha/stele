/* flood: low-priority publisher that writes the non-persistent object bulk as fast
 * as it can, for the priority demo. Plain open/write on /pps.
 * Usage: flood [COUNT]   (default 20000) */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    long count = argc > 1 ? atol(argv[1]) : 20000, failed = 0;
    int fd;

    mkdir("/pps/demo", 0755);
    mkdir("/pps/demo/flood", 0755);
    fd = open("/pps/demo/flood/bulk", O_WRONLY | O_CREAT, 0666);
    if (fd < 0) {
        perror("flood: open");
        return 1;
    }
    for (long i = 0; i < count; i++) {
        char buf[128];
        int n = snprintf(buf, sizeof buf, "[n]seq:n:%ld\n[n]payload::0123456789abcdef0123456789abcdef\n", i);

        if (write(fd, buf, (size_t)n) != n)
            failed++;
    }
    printf("flood: wrote %ld, failed %ld\n", count, failed);
    return failed ? 1 : 0;
}
