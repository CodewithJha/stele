/* SPDX-License-Identifier: Apache-2.0 */
/* media-player: simulated player publishing the current track once per second.
 * Plain open/write on /pps. Usage: media-player [SECONDS_TO_RUN] */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    int secs = argc > 1 ? atoi(argv[1]) : 30, duration = 214;

    mkdir("/pps/demo", 0755);
    mkdir("/pps/demo/media", 0755);
    for (int t = 0; t < secs; t++) {
        char buf[256];
        int fd = open("/pps/demo/media/PlayCurrent", O_WRONLY | O_CREAT, 0666);
        int n = snprintf(buf, sizeof buf, "title::Quiet Harbor\nartist::Stele Demo Band\nduration:n:%d\ntime:n:%d\n",
                         duration, t % duration);

        if (fd >= 0) {
            if (write(fd, buf, (size_t)n) != n)
                perror("media-player");
            close(fd);
        }
        sleep(1);
    }
    return 0;
}
