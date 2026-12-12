/* SPDX-License-Identifier: Apache-2.0 */
/* hvac-sim: simulated climate unit. Waits for changes of the control object,
 * and once per second moves the temperature one step towards the setpoint.
 * Reads control?wait,delta with poll(), writes status and zone2.
 * Plain open/read/write/poll on /pps, nothing Stele-specific.
 * Usage: hvac-sim [SECONDS_TO_RUN]   (default: run until killed) */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define ROOT "/pps/demo/hvac"

static double setpoint = 21.0, temp = 24.0, zone2 = 22.0;
static long fan = 1;
static char mode[32] = "auto";

static void apply(char *text)
{
    for (char *line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
        if (!strncmp(line, "setpoint_c:n:", 13)) setpoint = atof(line + 13);
        else if (!strncmp(line, "fan:n:", 6)) fan = atol(line + 6);
        else if (!strncmp(line, "mode::", 6)) snprintf(mode, sizeof mode, "%s", line + 6);
    }
}

static void publish(void)
{
    char buf[256];
    int n = snprintf(buf, sizeof buf, "temp_c:n:%.1f\nsetpoint_c:n:%.1f\nfan:n:%ld\nmode::%s\nac:b:%s\n", temp,
                     setpoint, fan, mode, temp > setpoint + 0.05 ? "true" : "false");
    int fd = open(ROOT "/status", O_WRONLY | O_CREAT, 0666);

    if (fd >= 0) {
        if (write(fd, buf, (size_t)n) != n)
            perror("hvac-sim: status");
        close(fd);
    }
    n = snprintf(buf, sizeof buf, "temp_c:n:%.1f\nsetpoint_c:n:%.1f\n", zone2, setpoint - 1.0);
    fd = open(ROOT "/zone2", O_WRONLY | O_CREAT, 0666);
    if (fd >= 0) {
        if (write(fd, buf, (size_t)n) != n)
            perror("hvac-sim: zone2");
        close(fd);
    }
}

int main(int argc, char **argv)
{
    time_t end = argc > 1 ? time(NULL) + atoi(argv[1]) : 0;
    int fd;
    char buf[4096];
    ssize_t r;

    mkdir("/pps/demo", 0755);
    mkdir(ROOT, 0755);
    close(open(ROOT "/control", O_WRONLY | O_CREAT, 0666));
    fd = open(ROOT "/control?wait,delta", O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "hvac-sim: open control: %s\n", strerror(errno));
        return 1;
    }
    /* the first read of a ?wait descriptor blocks only when the object is empty; poll first */
    publish();
    for (;;) {
        struct pollfd p = {fd, POLLIN, 0};
        int n = poll(&p, 1, 1000);

        if (n > 0 && (p.revents & POLLIN) && (r = read(fd, buf, sizeof buf - 1)) > 0) {
            buf[r] = 0;
            apply(buf);
        }
        if (temp > setpoint + 0.05) temp -= 0.5 * (double)fan > temp - setpoint ? temp - setpoint : 0.5 * (double)fan;
        else if (temp < setpoint - 0.05) temp += 0.5;
        zone2 += (setpoint - 1.0 - zone2) * 0.1;
        publish();
        if (end && time(NULL) >= end)
            return 0;
    }
}
