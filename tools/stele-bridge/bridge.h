/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_BRIDGE_BRIDGE_H
#define STELE_BRIDGE_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "net.h"
#include "pps_io.h"
#include "qpp_io.h"

/* stele-bridge logic (docs/BRIDGES.md). Single threaded and driven by
 * sb_bridge_step(): the caller decides when to call it (poll() loop in
 * main.c, a virtual clock in the tests). */

#define SB_WINDOW 16                    /* in-flight QoS 1 messages, section 3.5 */
#define SB_PUBACK_TIMEOUT_MS 20000u
#define SB_CONNECT_TIMEOUT_MS 10000u
#define SB_MAX_ATTRS 65536              /* section 9 */
#define SB_ECHO_ENTRIES 1024
#define SB_ECHO_WINDOW_MS 2000u
#define SB_PPS_RETRY_MS 500u
#define SB_RESCAN_MS 5000u

typedef enum sb_event_kind {
    SB_EV_BR = 1,
    SB_EV_MAP
} sb_event_kind_t;

/* Events of section 8, as plain data. The strings are valid only during the
 * callback. */
typedef struct sb_event {
    int kind;
    uint64_t t_ms;                      /* net clock */
    /* br */
    const char *link;                   /* "mqtt" */
    const char *state;                  /* connecting, connected, backoff, auth_failed, pps_lost, off */
    const char *broker, *client_id;
    const char *root;                   /* QPP root, NULL here */
    uint64_t published, acked, inflight, inbound, rejected, reconnects, purges,
        type_conflicts, stale;
    const char *last_error;             /* NULL when none */
    uint32_t backoff_ms;
    /* map */
    const char *path, *attr, *topic;
    int retain, qos;
    const char *qpp_type;               /* NULL: MQTT */
} sb_event_t;

typedef void (*sb_event_fn)(void *user, const sb_event_t *ev);

/* An sb_event_fn whose user pointer is a stele_ev_t *: serialises br and map
 * with stele_ev_br() and stele_ev_map() (events_out.c). */
void sb_event_emit(void *ev, const sb_event_t *e);
/* level 0: always shown (dry-run output, errors), 1: -v, 2: -vv */
typedef void (*sb_log_fn)(void *user, int level, const char *msg);

typedef struct sb_bridge_opts {
    const sb_config_t *cfg;             /* after sb_cfg_finish() */
    sb_pps_t pps;
    sb_net_t net;
    sb_qpp_io_t qpp;                    /* ops NULL: no QPP mirror even if [qpp] is enabled */
    sb_event_fn on_event;
    void *event_user;
    sb_log_fn log;
    void *log_user;
    int dry_run;                        /* -n: nothing is connected, publications are logged */
    const char *password;               /* NULL or empty: none */
    size_t password_len;
} sb_bridge_opts_t;

typedef struct sb_bridge sb_bridge_t;

typedef struct sb_bridge_stats {
    const char *state;
    uint64_t published, acked, inflight, inbound, rejected, reconnects, purges;
    uint32_t backoff_ms;                /* delay chosen for the current backoff */
    const char *last_error;
    int inbound_enabled;
} sb_bridge_stats_t;

sb_bridge_t *sb_bridge_new(const sb_bridge_opts_t *o);
void sb_bridge_free(sb_bridge_t *b);

/* Runs until nothing more can be done without time passing or I/O arriving. */
void sb_bridge_step(sb_bridge_t *b);
/* Orderly stop (SIGTERM): publish "offline", DISCONNECT, close everything. */
void sb_bridge_stop(sb_bridge_t *b);

void sb_bridge_stats(const sb_bridge_t *b, sb_bridge_stats_t *s);
/* Counters of the QPP mirror; s->state is "off" when there is none. */
void sb_bridge_qpp_stats(const sb_bridge_t *b, sb_qpp_stats_t *s);

/* For the poll() loop: how long to sleep at most, the socket descriptor (or
 * -1) and whether it has output pending, and the PPS descriptors. */
int sb_bridge_wait_ms(const sb_bridge_t *b);
int sb_bridge_net_fd(const sb_bridge_t *b);
int sb_bridge_want_write(const sb_bridge_t *b);
size_t sb_bridge_pps_fds(const sb_bridge_t *b, int *fds, size_t cap);

/* Topic helpers, exposed for tests. */
size_t sb_topic_encode(const char *rel, char *out, size_t cap);   /* percent-encoding */
int sb_topic_decode(const char *comp, size_t n, char *out, size_t cap);

#endif
