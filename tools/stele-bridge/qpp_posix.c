/* SPDX-License-Identifier: Apache-2.0 */
/* The QPP adapter: plain POSIX calls. Everything QPP-specific about file names
 * (the "?datatype=<type>,text" open modifier) lives here and in qpp_io.h. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "qpp_io.h"

static int px_mount_up(void *ctx, const char *mount)
{
    struct stat st;

    (void)ctx;
    if (stat(mount, &st) != 0)
        return errno;
    return S_ISDIR(st.st_mode) ? 0 : ENOTDIR;
}

static int px_mkdir(void *ctx, const char *path)
{
    (void)ctx;
    return mkdir(path, 0755) == 0 ? 0 : errno;
}

static int px_put(void *ctx, const char *path, const char *datatype, const char *text, size_t len)
{
    size_t plen = strlen(path) + strlen(datatype) + 32;
    char *name = malloc(plen), *buf = malloc(len + 1);
    int fd, rc = 0;

    (void)ctx;
    if (!name || !buf) {
        free(name);
        free(buf);
        return ENOMEM;
    }
    snprintf(name, plen, "%s?datatype=%s,text", path, datatype);
    memcpy(buf, text, len);
    buf[len] = '\0';
    fd = open(name, O_WRONLY | O_CREAT, 0644);
    if (fd < 0) {
        rc = errno;
    } else {
        ssize_t n = write(fd, buf, len + 1);

        if (n < 0)
            rc = errno;
        else if ((size_t)n != len + 1)
            rc = EIO;
        if (close(fd) != 0 && rc == 0)
            rc = errno;
    }
    free(name);
    free(buf);
    return rc;
}

static int px_unlink(void *ctx, const char *path)
{
    (void)ctx;
    return unlink(path) == 0 ? 0 : errno;
}

static int px_rmdir(void *ctx, const char *path)
{
    (void)ctx;
    return rmdir(path) == 0 ? 0 : errno;
}

static const sb_qpp_ops_t px_ops = {px_mount_up, px_mkdir, px_put, px_unlink, px_rmdir};

sb_qpp_io_t sb_qpp_posix(void)
{
    sb_qpp_io_t io = {&px_ops, NULL};

    return io;
}
