/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_BRIDGE_NET_H
#define STELE_BRIDGE_NET_H

#include <stddef.h>
#include <stdint.h>

/* Transport, clock and randomness as the bridge sees them. Tests replace all
 * of it so that time and faults are deterministic. Every call that returns
 * int returns 0 or an errno value. Nothing here blocks. */

#define SB_POLLIN 1
#define SB_POLLOUT 2
#define SB_POLLERR 4

typedef struct sb_net_ops {
    /* Starts a connection. 0: established; EINPROGRESS: call connect_done()
     * later; anything else: failed (no connection object). */
    int (*connect)(void *ctx, const char *host, uint16_t port, void **conn);
    /* 0: established, EINPROGRESS: not yet, other: failed (still to be closed). */
    int (*connect_done)(void *ctx, void *conn);
    /* *sent may be less than len, or 0 when the connection is full. */
    int (*send)(void *ctx, void *conn, const void *buf, size_t len, size_t *sent);
    /* 0 with *n > 0: data. 0 with *n == 0: the peer closed. EAGAIN: no data. */
    int (*recv)(void *ctx, void *conn, void *buf, size_t cap, size_t *n);
    /* Returns a mask of SB_POLLIN, SB_POLLOUT, SB_POLLERR that are ready now
     * among the requested events (SB_POLLERR is always reported). */
    int (*poll)(void *ctx, void *conn, int events);
    void (*close)(void *ctx, void *conn);
    /* Descriptor for the caller's own poll(), or -1. Optional (may be NULL). */
    int (*fd)(void *ctx, void *conn);
    uint64_t (*now_ms)(void *ctx);     /* monotonic */
    uint32_t (*random)(void *ctx);
} sb_net_ops_t;

typedef struct sb_net {
    const sb_net_ops_t *ops;
    void *ctx;
} sb_net_t;

/* Plain TCP over POSIX sockets, non-blocking. Name resolution uses
 * getaddrinfo() and can block for a name that is not a numeric address.
 * Written for QNX, only exercised on the host. */
sb_net_t sb_net_tcp(void);

#endif
