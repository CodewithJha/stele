/* SPDX-License-Identifier: Apache-2.0 */
/* hvac-panel: text display. Prints every change of the status object.
 * Reads status?wait,delta with poll(); nothing Stele-specific.
 * Usage: hvac-panel [SECONDS_TO_RUN] */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    time_t end = argc > 1 ? time(NULL) + atoi(argv[1]) : 0;
    char buf[4096];
    int fd;

    mkdir("/pps/demo", 0755);
    mkdir("/pps/demo/hvac", 0755);
    close(open("/pps/demo/hvac/status", O_WRONLY | O_CREAT, 0666));
    fd = open("/pps/demo/hvac/status?wait,delta", O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "hvac-panel: open: %s\n", strerror(errno));
        return 1;
    }
    for (;;) {
        struct pollfd p = {fd, POLLIN, 0};
        int n = poll(&p, 1, 500);

        if (n > 0 && (p.revents & POLLIN)) {
            ssize_t r = read(fd, buf, sizeof buf - 1);

            if (r > 0) {
                buf[r] = 0;
                printf("--- status change\n%s", buf);
                fflush(stdout);
            }
        }
        if (end && time(NULL) >= end)
            return 0;
    }
}
