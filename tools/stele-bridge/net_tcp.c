/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "net.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static int fd_of(void *conn)
{
    return (int)(intptr_t)conn - 1;
}

static int tcp_connect(void *ctx, const char *host, uint16_t port, void **conn)
{
    struct addrinfo hints, *res = NULL;
    char service[8];
    int fd, rc, fl;

    (void)ctx;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(service, sizeof service, "%u", (unsigned)port);
    if (getaddrinfo(host, service, &hints, &res) != 0 || !res)
        return EHOSTUNREACH;
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        rc = errno;
        freeaddrinfo(res);
        return rc;
    }
    fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0 ||
        fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
        rc = errno;
        close(fd);
        freeaddrinfo(res);
        return rc;
    }
    rc = connect(fd, res->ai_addr, res->ai_addrlen) == 0 ? 0 : errno;
    freeaddrinfo(res);
    if (rc != 0 && rc != EINPROGRESS) {
        close(fd);
        return rc;
    }
    *conn = (void *)(intptr_t)(fd + 1);
    return rc;
}

static int tcp_connect_done(void *ctx, void *conn)
{
    struct pollfd p = {.fd = fd_of(conn), .events = POLLOUT};
    int err = 0;
    socklen_t l = sizeof err;

    (void)ctx;
    if (poll(&p, 1, 0) <= 0)
        return EINPROGRESS;
    if (getsockopt(p.fd, SOL_SOCKET, SO_ERROR, &err, &l) != 0)
        return errno;
    return err;
}

static int tcp_send(void *ctx, void *conn, const void *buf, size_t len, size_t *sent)
{
    ssize_t n;

    (void)ctx;
    *sent = 0;
    do {
        n = send(fd_of(conn), buf, len, MSG_NOSIGNAL);
    } while (n < 0 && errno == EINTR);
    if (n < 0)
        return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : errno;
    *sent = (size_t)n;
    return 0;
}

static int tcp_recv(void *ctx, void *conn, void *buf, size_t cap, size_t *n)
{
    ssize_t r;

    (void)ctx;
    *n = 0;
    do {
        r = recv(fd_of(conn), buf, cap, 0);
    } while (r < 0 && errno == EINTR);
    if (r < 0)
        return errno;           /* EAGAIN means no data */
    *n = (size_t)r;
    return 0;
}

static int tcp_poll(void *ctx, void *conn, int events)
{
    struct pollfd p = {.fd = fd_of(conn)};
    int r = 0;

    (void)ctx;
    if (events & SB_POLLIN)
        p.events |= POLLIN;
    if (events & SB_POLLOUT)
        p.events |= POLLOUT;
    if (poll(&p, 1, 0) <= 0)
        return 0;
    if (p.revents & POLLIN)
        r |= SB_POLLIN;
    if (p.revents & POLLOUT)
        r |= SB_POLLOUT;
    if (p.revents & (POLLERR | POLLHUP | POLLNVAL))
        r |= SB_POLLERR | SB_POLLIN;   /* let recv() report the reason */
    return r;
}

static void tcp_close(void *ctx, void *conn)
{
    (void)ctx;
    close(fd_of(conn));
}

static int tcp_fd(void *ctx, void *conn)
{
    (void)ctx;
    return fd_of(conn);
}

static uint64_t tcp_now_ms(void *ctx)
{
    struct timespec ts;

    (void)ctx;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static uint32_t tcp_random(void *ctx)
{
    static int seeded;
    uint32_t v = 0;
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);

    (void)ctx;
    if (fd >= 0) {
        ssize_t n = read(fd, &v, sizeof v);
        close(fd);
        if (n == (ssize_t)sizeof v)
            return v;
    }
    if (!seeded) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        srand((unsigned)(ts.tv_nsec ^ (long)getpid()));
        seeded = 1;
    }
    return ((uint32_t)rand() << 16) ^ (uint32_t)rand();
}

static const sb_net_ops_t tcp_ops = {
    .connect = tcp_connect,
    .connect_done = tcp_connect_done,
    .send = tcp_send,
    .recv = tcp_recv,
    .poll = tcp_poll,
    .close = tcp_close,
    .fd = tcp_fd,
    .now_ms = tcp_now_ms,
    .random = tcp_random,
};

sb_net_t sb_net_tcp(void)
{
    sb_net_t n = {&tcp_ops, NULL};
    return n;
}
