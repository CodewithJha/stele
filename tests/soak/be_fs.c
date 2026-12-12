/* SPDX-License-Identifier: Apache-2.0 */
/* fs backend: a mounted steled (or any directory) through plain POSIX calls. */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "soak.h"

static const char *MNT = "/pps";

void sk_fs_set_mount(const char *mnt)
{
    MNT = mnt;
}

static void full(char *out, size_t cap, const char *path, const char *suffix)
{
    snprintf(out, cap, "%s%s%s", MNT, path, suffix);
}

static int f_mkdir(const char *path)
{
    char p[SK_PATHMAX + 64];

    full(p, sizeof p, path, "");
    if (mkdir(p, 0755) != 0 && errno != EEXIST)
        return errno;
    return 0;
}

static int f_write(const char *path, const char *text, int create, int sync)
{
    char p[SK_PATHMAX + 64];
    size_t n = strlen(text);
    int fd, rc = 0;

    full(p, sizeof p, path, "");
    fd = open(p, O_WRONLY | (create ? O_CREAT : 0), 0666);
    if (fd < 0)
        return errno;
    if (write(fd, text, n) != (ssize_t)n)
        rc = errno ? errno : EIO;
    if (!rc && sync && fsync(fd) != 0)
        rc = errno;
    close(fd);
    return rc;
}

static int f_read(const char *path, char *buf, size_t cap, size_t *n)
{
    char p[SK_PATHMAX + 64];
    int fd;
    ssize_t r;

    full(p, sizeof p, path, "");
    fd = open(p, O_RDONLY);
    if (fd < 0)
        return errno;
    r = read(fd, buf, cap);
    close(fd);
    if (r < 0)
        return errno;
    *n = (size_t)r;
    return 0;
}

static int f_unlink(const char *path)
{
    char p[SK_PATHMAX + 64];

    full(p, sizeof p, path, "");
    return unlink(p) == 0 ? 0 : errno;
}

static int f_list(const char *path, void (*cb)(void *, const char *), void *ctx)
{
    char p[SK_PATHMAX + 64];
    DIR *d;
    struct dirent *de;

    full(p, sizeof p, path, "");
    d = opendir(p);
    if (!d)
        return errno;
    while ((de = readdir(d)) != NULL)
        if (strcmp(de->d_name, ".") && strcmp(de->d_name, ".."))
            cb(ctx, de->d_name);
    closedir(d);
    return 0;
}

static void *f_sub_open(const char *path, int passive)
{
    char p[SK_PATHMAX + 64];
    int fd;

    full(p, sizeof p, path, passive ? "?delta" : "?wait,delta");
    fd = open(p, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return NULL;
    return (void *)(intptr_t)(fd + 1);
}

static long f_sub_read(void *sub, char *buf, size_t cap, int timeout_ms)
{
    int fd = (int)(intptr_t)sub - 1;
    struct pollfd pf = { fd, POLLIN, 0 };
    ssize_t r;
    int pr = poll(&pf, 1, timeout_ms);

    if (pr < 0)
        return -errno;
    if (pr == 0)
        return 0;
    r = read(fd, buf, cap);
    if (r < 0)
        return errno == EAGAIN ? 0 : -errno;
    return r;
}

static void f_sub_close(void *sub)
{
    close((int)(intptr_t)sub - 1);
}

const sk_backend_t sk_fs_backend = { "fs", f_mkdir, f_write, f_read, f_unlink, f_list,
                                     f_sub_open, f_sub_read, f_sub_close };
