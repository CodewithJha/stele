/* SPDX-License-Identifier: Apache-2.0 */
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

#include "pps_io.h"
#include "stele/limits.h"

/* The handle is the file descriptor plus one (so that fd 0 is not NULL). */
static int fd_of(void *h)
{
    return (int)(intptr_t)h - 1;
}

static int px_open(void *ctx, const char *path, const char *opts, void **h)
{
    char full[1100];
    int fd, n;

    (void)ctx;
    n = opts && opts[0] ? snprintf(full, sizeof full, "%s?%s", path, opts)
                        : snprintf(full, sizeof full, "%s", path);
    if (n < 0 || (size_t)n >= sizeof full)
        return ENAMETOOLONG;
    /* PPS opens are non-blocking by default; O_NONBLOCK keeps that explicit. */
    fd = open(full, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return errno;
    *h = (void *)(intptr_t)(fd + 1);
    return 0;
}

static int px_read(void *ctx, void *h, char *buf, size_t cap, size_t *len)
{
    ssize_t n;

    (void)ctx;
    *len = 0;
    do {
        n = read(fd_of(h), buf, cap);
    } while (n < 0 && errno == EINTR);
    if (n < 0)
        return errno == EAGAIN ? 0 : errno;
    *len = (size_t)n;
    return 0;
}

static void px_close(void *ctx, void *h)
{
    (void)ctx;
    close(fd_of(h));
}

static int px_ready(void *ctx, void *h)
{
    struct pollfd p = {.fd = fd_of(h), .events = POLLIN};

    (void)ctx;
    /* Any event counts: after steled dies QNX reports revents 0x1000 (checked on the guest, not POLLIN, POLLERR or POLLHUP),
     * and only a read() shows the descriptor is dead. */
    return poll(&p, 1, 0) > 0 && p.revents != 0;
}

static int px_fd(void *ctx, void *h)
{
    (void)ctx;
    return fd_of(h);
}

static int px_write_attr(void *ctx, const char *path, const char *attr, const char *enc,
                         const char *val, size_t vlen)
{
    size_t al = strlen(attr), el = strlen(enc);
    size_t total = al + el + vlen + 3;
    char *line;
    int fd;
    ssize_t n;
    int rc = 0;

    (void)ctx;
    if (vlen > STELE_REC_PAYLOAD_MAX)
        return EFBIG;
    line = malloc(total);
    if (!line)
        return ENOMEM;
    memcpy(line, attr, al);
    line[al] = ':';
    memcpy(line + al + 1, enc, el);
    line[al + 1 + el] = ':';
    if (vlen)
        memcpy(line + al + el + 2, val, vlen);
    line[total - 1] = '\n';
    /* no O_CREAT: the bridge never creates objects */
    fd = open(path, O_WRONLY | O_APPEND | O_CLOEXEC);
    if (fd < 0) {
        rc = errno;
    } else {
        do {
            n = write(fd, line, total);
        } while (n < 0 && errno == EINTR);
        if (n < 0)
            rc = errno;
        else if ((size_t)n != total)
            rc = EIO;
        close(fd);
    }
    free(line);
    return rc;
}

static int px_list(void *ctx, const char *dir,
                   void (*cb)(void *user, const char *name, int is_dir), void *user)
{
    DIR *d = opendir(dir);
    struct dirent *e;

    (void)ctx;
    if (!d)
        return errno;
    while ((e = readdir(d)) != NULL) {
        struct stat st;
        char full[1100];
        int n;

        if (e->d_name[0] == '.')
            continue;
        n = snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        if (n < 0 || (size_t)n >= sizeof full || stat(full, &st) != 0)
            continue;
        cb(user, e->d_name, S_ISDIR(st.st_mode));
    }
    closedir(d);
    return 0;
}

static const sb_pps_ops_t posix_ops = {
    .open = px_open,
    .read = px_read,
    .close = px_close,
    .ready = px_ready,
    .fd = px_fd,
    .write_attr = px_write_attr,
    .list = px_list,
    .change_seq = NULL,
};

sb_pps_t sb_pps_posix(void)
{
    sb_pps_t p = {&posix_ops, NULL};
    return p;
}
