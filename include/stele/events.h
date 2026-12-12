/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_EVENTS_H
#define STELE_EVENTS_H

#include <stddef.h>
#include <stdint.h>

#include "stele/delta.h"
#include "stele/journal.h"
#include "stele/tree.h"

/* Event stream serialiser and emitter (docs/INSPECTOR-UI.md section 3,
 * ARCHITECTURE section 11). One emitter instance has one source label and
 * one sequence counter. It is single threaded: the caller serialises calls,
 * as steled does under tree_lock. There is no ring and no sender thread in
 * this module; sinks are called directly. */

#define STELE_VERSION "0.1.0-dev"
#define STELE_EV_FORMAT 1
#define STELE_EV_DGRAM_MAX 1200     /* INSPECTOR-UI 3.1 */
#define STELE_EV_VALUE_MAX 256      /* INSPECTOR-UI 3.2 */
#define STELE_EV_MAX_SINKS 4
#define STELE_EV_SWEEP_RATE 200     /* obj events per second */
#define STELE_EV_SWEEP_PERIOD_S 60
#define STELE_EV_SYNC_PERIOD_S 1

typedef struct stele_ev stele_ev_t;

/* Where datagrams go. send() gets one complete JSON object without a
 * newline and returns 0 or an errno value (only counted, never retried). */
typedef struct stele_ev_sink {
    void *ctx;
    int (*send)(void *ctx, const char *data, size_t len);
    void (*close)(void *ctx);            /* optional */
} stele_ev_sink_t;

typedef struct stele_ev_opts {
    const char *src;                     /* "qemu1", "qemu1/bridge" */
    const char *mount;                   /* "/pps" when NULL */
    const char *mode;                    /* extra "mode" field of hello, e.g. "sim"; may be NULL */
    int novalues;                        /* ",novalues": values are replaced by their lengths */
    uint64_t (*now_ns)(void *);          /* CLOCK_REALTIME when NULL */
    void *now_ctx;
} stele_ev_opts_t;

typedef struct stele_ev_stats {
    uint64_t seq;          /* last sequence number used (= events built) */
    uint64_t sent;         /* datagrams handed to the sinks */
    uint64_t too_big;      /* events dropped because they could not fit 1 200 bytes */
    uint64_t send_errors;  /* sink send() failures (summed over sinks) */
    uint64_t split;        /* events that were split into parts */
    uint64_t cut;          /* attribute values shortened */
} stele_ev_stats_t;

stele_ev_t *stele_ev_new(const stele_ev_opts_t *o);
/* Detaches from the tree and closes the sinks that it owns. */
void stele_ev_free(stele_ev_t *ev);
/* own: close() is called by stele_ev_free. Returns 0 or ENOSPC. */
int stele_ev_add_sink(stele_ev_t *ev, const stele_ev_sink_t *sink, int own);
void stele_ev_stats(const stele_ev_t *ev, stele_ev_stats_t *out);
int stele_ev_novalues(const stele_ev_t *ev);

/* ---- sinks and spec strings (events_sink.c) ----------------------------- */

typedef enum stele_ev_spec_kind {
    STELE_EVSPEC_OFF = 0,
    STELE_EVSPEC_UDP,
    STELE_EVSPEC_FILE            /* path "-" is standard output */
} stele_ev_spec_kind_t;

typedef struct stele_ev_spec {
    int kind;
    char host[256];
    unsigned port;
    char path[512];
    int novalues;
} stele_ev_spec_t;

/* "udp:<host>:<port>[,novalues]", "file:<path>[,novalues]", "-[,novalues]".
 * "serial:..." is refused: not implemented in this build. Returns 0 or -1
 * with a message in err. */
int stele_ev_spec_parse(const char *text, stele_ev_spec_t *out, char *err, size_t errcap);
/* Opens the sink of a parsed spec. Returns 0 or an errno value. */
int stele_ev_spec_open(const stele_ev_spec_t *spec, stele_ev_sink_t *out);
int stele_ev_sink_udp(const char *host, unsigned port, stele_ev_sink_t *out);
/* One line per event, flushed after each. "-" is standard output (never closed). */
int stele_ev_sink_file(const char *path, stele_ev_sink_t *out);

/* ---- tree and OCB integration ------------------------------------------ */

/* Installs the event hook and the purge hook on the tree. The hook first
 * calls the event hook that was installed before (the delta engine when
 * none), then emits cr, rm, tr, w and wk, then pg. Replaces any earlier
 * attachment. Call before opening OCBs on a new tree. */
int stele_ev_attach(stele_ev_t *ev, stele_tree_t *t);
/* Removes the hooks and forgets all OCBs (models a restart of the server). */
void stele_ev_detach(stele_ev_t *ev);

/* Who performs the operations that follow. Used for the pid, prio and ocb
 * fields of cr, rm, tr and of w when the writer OCB is not registered. */
void stele_ev_actor(stele_ev_t *ev, unsigned pid, int prio, stele_ocb_t *ocb);

/* OCB life cycle with events. opts_text is the text after '?' ("" for none).
 * The OCB gets a numeric id (1, 2, ...) in order of opening. */
int stele_ev_ocb_open(stele_ev_t *ev, stele_tree_t *t, stele_node_t *node,
                      const char *opts_text, unsigned pid, unsigned tid, int prio,
                      stele_ocb_t **out);
void stele_ev_ocb_close(stele_ev_t *ev, stele_ocb_t *ocb);
void stele_ev_ocb_close_w(stele_ev_t *ev, stele_ocb_t *ocb, stele_wakelist_t *wake);
/* stele_ocb_read() plus the wt event: an OCB opened with ?wait whose read
 * returns nothing enters Waiting, and the next wk or successful read ends it. */
int stele_ev_ocb_read(stele_ev_t *ev, stele_ocb_t *ocb, char *buf, size_t cap, size_t *len);
/* Id of a registered OCB, 0 when unknown. */
uint64_t stele_ev_ocb_id(const stele_ev_t *ev, const stele_ocb_t *ocb);
int stele_ev_ocb_waiting(const stele_ev_t *ev, const stele_ocb_t *ocb);

/* Periodic work: the sync event every second, and the obj resync sweep
 * (after hello, then every 60 s, at most 200 per second). */
void stele_ev_tick(stele_ev_t *ev);
/* Starts a sweep at the next tick. */
void stele_ev_request_sweep(stele_ev_t *ev);

/* ---- events that are not produced by the tree hooks -------------------- */

typedef struct stele_ev_hello {
    unsigned pid;
    const char *sync;                    /* "group:50" */
    const char *dir;                     /* persistence directory, NULL for none */
    uint64_t boot;
    const stele_limits_t *limits;        /* NULL: defaults */
} stele_ev_hello_t;

/* Also requests a sweep. */
void stele_ev_hello(stele_ev_t *ev, const stele_ev_hello_t *h);
/* j, cp, rc and journal_error. Signature fits stele_persist_opts_t.on_event
 * with event_ctx = the emitter. */
void stele_ev_pevent_cb(void *ev, const stele_pevent_t *pe);
/* A limit was hit (ARCHITECTURE section 10). err is an errno value. */
void stele_ev_lim(stele_ev_t *ev, const char *key, const char *path, uint64_t ocb,
                  unsigned pid, int err);

/* Direct emitters used by the hooks, public so that tests can feed
 * arbitrary content. path is absolute (with the mount point). */
void stele_ev_w(stele_ev_t *ev, const char *path, uint64_t cseq, const stele_attrchg_t *chg,
                size_t n, uint64_t ocb, unsigned pid, int prio, int np);
void stele_ev_node(stele_ev_t *ev, const char *kind, const char *path, int is_dir,
                   uint64_t ocb, unsigned pid);             /* cr, rm; tr ignores is_dir */
void stele_ev_obj(stele_ev_t *ev, const char *path, uint64_t ver, const stele_attr_t *attrs,
                  size_t n, int np);

/* Bridge events (BRIDGES section 8). Strings may be NULL (null). */
typedef struct stele_ev_br {
    const char *link, *state, *broker, *client_id, *root;
    uint64_t published, acked, inflight, inbound, rejected, reconnects, purges,
        type_conflicts, stale;
    const char *last_error;
    uint32_t backoff_ms;
} stele_ev_br_t;

typedef struct stele_ev_map {
    const char *path, *attr, *topic;
    int retain, qos;
    const char *qpp_type;
} stele_ev_map_t;

void stele_ev_br(stele_ev_t *ev, const stele_ev_br_t *b);
void stele_ev_map(stele_ev_t *ev, const stele_ev_map_t *m);

/* Name of an errno value ("ENOSPC"), or "E<number>" when not in the table. */
const char *stele_ev_errname(int err, char *buf, size_t cap);

#endif
