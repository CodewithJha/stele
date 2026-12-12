/* SPDX-License-Identifier: Apache-2.0 */
/* hvac-ctl: write a setpoint, fan speed and mode to the control object.
 * Plain open/write on /pps, nothing Stele-specific.
 * Usage: hvac-ctl SETPOINT_C [FAN [MODE]] */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ROOT "/pps/demo/hvac"

int main(int argc, char **argv)
{
    char buf[256];
    int fd, n;

    if (argc < 2) {
        fprintf(stderr, "usage: hvac-ctl SETPOINT_C [FAN [MODE]]\n");
        return 2;
    }
    mkdir(ROOT, 0755);
    fd = open(ROOT "/control", O_WRONLY | O_CREAT, 0666);
    if (fd < 0) {
        fprintf(stderr, "hvac-ctl: open: %s\n", strerror(errno));
        return 1;
    }
    n = snprintf(buf, sizeof buf, "setpoint_c:n:%s\n", argv[1]);
    if (argc > 2)
        n += snprintf(buf + n, sizeof buf - (size_t)n, "fan:n:%s\n", argv[2]);
    if (argc > 3)
        n += snprintf(buf + n, sizeof buf - (size_t)n, "mode::%s\n", argv[3]);
    if (write(fd, buf, (size_t)n) != n) {
        fprintf(stderr, "hvac-ctl: write: %s\n", strerror(errno));
        return 1;
    }
    return 0;
}
