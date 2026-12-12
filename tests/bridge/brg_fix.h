/* SPDX-License-Identifier: Apache-2.0 */
/* Fixture for the bridge logic tests: tree, in-process PPS, fake broker and
 * a virtual clock. */
#ifndef STELE_TEST_BRG_FIX_H
#define STELE_TEST_BRG_FIX_H

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../support/fakebroker.h"
#include "../support/helpers.h"
#ifndef BRG_FIX_NO_TAP
#include "../tap.h"
#endif
#include "bridge.h"
#include "config.h"
#include "pps_mem.h"
#include "stele/tree.h"

typedef struct env {
    stele_tree_t *tree;
    th_rec_log_t log;
    sb_pps_mem_t *mem;
    fb_t fb;
    sb_config_t cfg;
    sb_bridge_t *br;
    sb_qpp_io_t qio;                    /* ops NULL: no QPP mirror */
    int nqbr;
    sb_event_t last_qbr;
    char err[256];
    /* events */
    int nbr, nmap;
    sb_event_t last_br;
    char last_state[32], last_error[128];
    char maps[32][256];
    char logbuf[8192];
    int drylines;
} env_t;

static inline void env_event(void *u, const sb_event_t *ev)
{
    env_t *e = u;
    if (ev->kind == SB_EV_BR && ev->link && strcmp(ev->link, "qpp") == 0) {
        e->nqbr++;
        e->last_qbr = *ev;
    } else if (ev->kind == SB_EV_BR) {
        e->nbr++;
        e->last_br = *ev;
        snprintf(e->last_state, sizeof e->last_state, "%s", ev->state ? ev->state : "");
        snprintf(e->last_error, sizeof e->last_error, "%s", ev->last_error ? ev->last_error : "");
    } else if (ev->kind == SB_EV_MAP) {
        if (e->nmap < 32)
            snprintf(e->maps[e->nmap], sizeof e->maps[0], "%s %s %s r%d q%d", ev->path,
                     ev->attr, ev->topic, ev->retain, ev->qos);
        e->nmap++;
    }
}

static inline void env_log(void *u, int level, const char *msg)
{
    env_t *e = u;
    size_t n = strlen(e->logbuf);
    if (level == 0 && strstr(msg, "would publish"))
        e->drylines++;
    snprintf(e->logbuf + n, sizeof e->logbuf - n, "%s\n", msg);
}

static inline stele_node_t *env_obj(env_t *e, const char *p)
{
    stele_node_t *n = NULL;
    stele_tree_create(e->tree, p, 0644, 0, 0, 0, NULL, &n);
    return n;
}

static inline stele_node_t *env_find(env_t *e, const char *p)
{
    return stele_tree_lookup(e->tree, p);
}

static inline void env_dirs(env_t *e)
{
    stele_tree_mkdir(e->tree, "demo", 0755, 0, 0, NULL, NULL);
    stele_tree_mkdir(e->tree, "demo/hvac", 0755, 0, 0, NULL, NULL);
    stele_tree_mkdir(e->tree, "demo/ctl", 0755, 0, 0, NULL, NULL);
}

static const char *const env_cfg_default =
    "[bridge]\nmount = /pps\nlabel = t1\n"
    "[export]\npath = /pps/demo/hvac/**\n"
    "[mqtt]\nbroker = 10.0.0.1:1883\nkeepalive = 30\n";

static inline void env_init(env_t *e, const char *cfgtext, int dry)
{
    memset(e, 0, sizeof *e);
    e->tree = stele_tree_new(NULL);
    e->log.next_seq = 1;
    stele_tree_set_hooks(e->tree, th_jhook, &e->log, NULL, NULL);
    env_dirs(e);
    e->mem = sb_pps_mem_new(e->tree, "/pps");
    fb_init(&e->fb);
    e->fb.now_ms = 1000;
    sb_cfg_init(&e->cfg);
    if (sb_cfg_parse(&e->cfg, cfgtext ? cfgtext : env_cfg_default,
                     strlen(cfgtext ? cfgtext : env_cfg_default), e->err, sizeof e->err) ||
        sb_cfg_finish(&e->cfg, dry, e->err, sizeof e->err)) {
        printf("# config: %s\n", e->err);
        abort();
    }
}

static inline void env_start(env_t *e, int dry, const char *pw)
{
    sb_bridge_opts_t o;
    memset(&o, 0, sizeof o);
    o.cfg = &e->cfg;
    o.pps = sb_pps_mem_iface(e->mem);
    o.net = fb_net(&e->fb);
    o.qpp = e->qio;
    o.on_event = env_event;
    o.event_user = e;
    o.log = env_log;
    o.log_user = e;
    o.dry_run = dry;
    o.password = pw;
    o.password_len = pw ? strlen(pw) : 0;
    e->br = sb_bridge_new(&o);
    if (!e->br) {
        printf("# sb_bridge_new failed\n");
        abort();
    }
}

static inline void env_free(env_t *e)
{
    if (e->br)
        sb_bridge_free(e->br);
    sb_pps_mem_free(e->mem);
    fb_free(&e->fb);
    stele_tree_free(e->tree);
}

/* Advances the virtual clock by ms, in steps of at most 50 ms, running the
 * bridge at every step. */
static inline void env_run(env_t *e, uint64_t ms)
{
    uint64_t end = e->fb.now_ms + ms;
    sb_bridge_step(e->br);
    while (e->fb.now_ms < end) {
        uint64_t d = end - e->fb.now_ms;
        e->fb.now_ms += d > 50 ? 50 : d;
        sb_bridge_step(e->br);
    }
}

static inline sb_bridge_stats_t env_stats(env_t *e)
{
    sb_bridge_stats_t s;
    sb_bridge_stats(e->br, &s);
    return s;
}

#endif
