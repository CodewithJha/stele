#define _POSIX_C_SOURCE 200809L
#include "sim.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bridge.h"
#include "config.h"
#include "net.h"
#include "pps_mem.h"
#include "rec.h"
#include "replay.h"
#include "stele/journal.h"
#include "stele/tree.h"
#include "stele/util.h"

/* Simulated pids and priorities of the scenario processes. They only exist
 * so the event stream looks like the real demo system; no scheduling claims
 * are made (the flood and gauge priorities are scenario parameters, not RT
 * priorities). */
#define PID_THERMO 4101
#define PID_HVAC_CTL 4102
#define PID_DISPLAY 4103
#define PID_MEDIA 4201
#define PID_FLOOD 4301
#define PID_GAUGE_PUB 4302
#define PID_GAUGE_SUB 4303

#define TICK_NS 10000000ull /* 10 ms of virtual time per tick */

typedef struct sim {
    sim_opts_t o;
    stele_ev_t *ev;
    stele_tree_t *t;
    sim_report_t rep;
    uint64_t rng;
    uint64_t vnow;           /* virtual clock, ns since the epoch */
    int persist;
    /* scenario state */
    stele_ocb_t *sub;        /* display or gauge subscriber */
    double temp, setpoint;
    unsigned fan;
    int ac;
    unsigned track;
    double media_time, media_dur;
    uint64_t seq;            /* gauge sequence number */
    double kph;
    uint64_t last_gauge;     /* vnow of the last gauge update the subscriber saw */
    uint64_t last_gauge_seq;
    /* bridge (optional) */
    sb_config_t cfg;
    sb_pps_mem_t *pps;
    sb_bridge_t *brg;
} sim_t;

void sim_opts_defaults(sim_opts_t *o)
{
    memset(o, 0, sizeof *o);
    o->scenario = "hvac";
    o->seed = 1;
    o->duration_s = 20;
    o->loops = 1;
    o->label = "sim1";
    o->t0 = 1796810400.0;
}

/* ---- virtual clock and PRNG ---------------------------------------------- */

static uint64_t sim_clock(void *ctx)
{
    return ((sim_t *)ctx)->vnow;
}

static uint64_t rnd(sim_t *s)
{
    uint64_t x = s->rng;

    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    s->rng = x;
    return x * 0x2545F4914F6CDD1Dull >> 11;
}

/* ---- tree helpers --------------------------------------------------------- */

static stele_node_t *mkobj(sim_t *s, const char *path)
{
    stele_node_t *n = NULL;

    stele_tree_create(s->t, path, 0644, 0, 0, 0, NULL, &n);
    return n;
}

static void release(sim_t *s, stele_node_t *n)
{
    if (n)
        stele_node_release(s->t, n);
}

static void sim_puts(sim_t *s, const char *path, const char *text)
{
    stele_node_t *n = stele_tree_lookup(s->t, path);
    stele_wbatch_t b;
    stele_wakelist_t w;

    if (!n)
        return;
    if (stele_parse_write(text, strlen(text), NULL, &b) != 0)
        return;
    stele_wakelist_init(&w);
    if (stele_apply(s->t, n, &b, NULL, &w) == 0)
        s->rep.writes++;
    stele_wakelist_free(&w);
    stele_wbatch_free(&b);
}

static void actor(sim_t *s, unsigned pid, int prio)
{
    if (s->ev)
        stele_ev_actor(s->ev, pid, prio, NULL);
}

static double attr_num(sim_t *s, const char *path, const char *name, double dflt)
{
    stele_node_t *n = stele_tree_lookup(s->t, path);
    const stele_attr_t *a;
    double v;

    if (!n)
        return dflt;
    a = stele_node_attr(n, name);
    if (!a)
        return dflt;
    v = strtod(a->value, NULL);
    return v;
}

/* ---- persistence ----------------------------------------------------------- */

static void sim_pev(void *ctx, const stele_pevent_t *pe)
{
    sim_t *s = ctx;

    switch (pe->kind) {
    case STELE_PEV_J: s->rep.pev_j++; break;
    case STELE_PEV_CP: s->rep.pev_cp++; break;
    case STELE_PEV_RC:
        s->rep.pev_rc++;
        s->rep.rc_clean = pe->clean;
        break;
    case STELE_PEV_ERR: s->rep.pev_err++; break;
    default: break;
    }
    if (s->ev)
        stele_ev_pevent_cb(s->ev, pe);
}

static int tree_open(sim_t *s)
{
    if (!s->persist) {
        s->t = stele_tree_new(NULL);
        if (!s->t)
            return ENOMEM;
        stele_tree_set_clock(s->t, sim_clock, s);
        return 0;
    }
    {
        stele_persist_opts_t po;
        stele_recovery_t info;
        int rc;

        memset(&po, 0, sizeof po);
        po.dir = s->o.persist_dir;
        po.sync = STELE_SYNC_GROUP;
        po.group_ms = 50;
        po.now_ns = sim_clock;
        po.now_ctx = s;
        po.on_event = sim_pev;
        po.event_ctx = s;
        rc = stele_tree_open(&po, &s->t, &info);
        return rc;
    }
}

/* Kill-style crash: the tree is dropped without an orderly stop, then
 * recovered from the journal. OCBs of the old tree die with it. */
static int sim_crash(sim_t *s)
{
    if (s->brg) {
        sb_bridge_stop(s->brg);
        sb_bridge_free(s->brg);
        s->brg = NULL;
        sb_pps_mem_free(s->pps);
        s->pps = NULL;
    }
    if (s->ev)
        stele_ev_detach(s->ev);
    if (s->sub) {
        stele_ocb_close(s->sub);
        s->sub = NULL;
    }
    stele_tree_abandon(s->t);
    s->t = NULL;
    return tree_open(s);
}

/* ---- bridge (optional, against a real broker) ------------------------------ */

static void sim_br_event(void *user, const sb_event_t *e)
{
    sim_t *s = user;

    if (!s->ev)
        return;
    if (e->kind == SB_EV_BR) {
        stele_ev_br_t b;

        memset(&b, 0, sizeof b);
        b.link = e->link;
        b.state = e->state;
        b.broker = e->broker;
        b.client_id = e->client_id;
        b.root = e->root;
        b.published = e->published;
        b.acked = e->acked;
        b.inflight = e->inflight;
        b.inbound = e->inbound;
        b.rejected = e->rejected;
        b.reconnects = e->reconnects;
        b.purges = e->purges;
        b.type_conflicts = e->type_conflicts;
        b.stale = e->stale;
        b.last_error = e->last_error;
        b.backoff_ms = e->backoff_ms;
        stele_ev_br(s->ev, &b);
    } else if (e->kind == SB_EV_MAP) {
        stele_ev_map_t m;

        memset(&m, 0, sizeof m);
        m.path = e->path;
        m.attr = e->attr;
        m.topic = e->topic;
        m.retain = e->retain;
        m.qos = e->qos;
        m.qpp_type = e->qpp_type;
        stele_ev_map(s->ev, &m);
    }
}

static int bridge_start(sim_t *s, char *err, size_t errcap)
{
    char text[1600];
    sb_bridge_opts_t bo;
    int n;

    n = snprintf(text, sizeof text,
                 "[bridge]\nmount = /pps\nlabel = %s-bridge\n\n"
                 "[export]\npath = /pps/demo/**\n\n"
                 "[mqtt]\nenabled = yes\nbroker = %s\nclient_id = stele-sim\n"
                 "prefix = stele/sim\npayload = json\nkeepalive = 30\n",
                 s->o.label, s->o.bridge);
    if (n < 0 || (size_t)n >= sizeof text) {
        snprintf(err, errcap, "bridge configuration too long");
        return EINVAL;
    }
    sb_cfg_init(&s->cfg);
    if (sb_cfg_parse(&s->cfg, text, strlen(text), err, errcap) != 0)
        return EINVAL;
    if (sb_cfg_finish(&s->cfg, 0, err, errcap) != 0)
        return EINVAL;
    s->pps = sb_pps_mem_new(s->t, "/pps");
    if (!s->pps)
        return ENOMEM;
    memset(&bo, 0, sizeof bo);
    bo.cfg = &s->cfg;
    bo.pps = sb_pps_mem_iface(s->pps);
    bo.net = sb_net_tcp();
    bo.on_event = sim_br_event;
    bo.event_user = s;
    s->brg = sb_bridge_new(&bo);
    if (!s->brg) {
        snprintf(err, errcap, "out of memory");
        return ENOMEM;
    }
    s->rep.bridge = 1;
    return 0;
}

/* ---- scenarios -------------------------------------------------------------- */

static void hvac_init(sim_t *s)
{
    stele_node_t *n;

    actor(s, 4100, 10);           /* the simulated steled */

    if (!stele_tree_lookup(s->t, "demo"))
        stele_tree_mkdir(s->t, "demo", 0755, 0, 0, NULL, NULL);
    if (!stele_tree_lookup(s->t, "demo/hvac"))
        stele_tree_mkdir(s->t, "demo/hvac", 0755, 0, 0, NULL, NULL);
    if (!stele_tree_lookup(s->t, "demo/hvac/control")) {
        n = mkobj(s, "demo/hvac/control");
        release(s, n);
        actor(s, PID_HVAC_CTL, 11);
        sim_puts(s, "demo/hvac/control", "setpoint_c:n:22.0\nfan:n:1\nmode::auto\n");
    }
    if (!stele_tree_lookup(s->t, "demo/hvac/status")) {
        n = mkobj(s, "demo/hvac/status");
        release(s, n);
        actor(s, PID_THERMO, 10);
        sim_puts(s, "demo/hvac/status",
                 "temp_c:n:21.5\nsetpoint_c:n:22.0\nfan:n:1\nmode::auto\nac:b:false\n");
        n = mkobj(s, "demo/hvac/zone2");
        release(s, n);
        sim_puts(s, "demo/hvac/zone2", "temp_c:n:20.8\n");
    }
    s->temp = 21.5;
    s->setpoint = 22.0;
    if (!s->sub && s->ev) {
        stele_node_t *st = stele_tree_lookup(s->t, "demo/hvac/status");

        stele_ev_ocb_open(s->ev, s->t, st, "wait,delta", PID_DISPLAY, 1, 12, &s->sub);
    }
}

static void sub_read(sim_t *s)
{
    static char buf[16384];
    size_t len = 0;

    if (!s->sub || !s->ev)
        return;
    if (stele_ev_ocb_read(s->ev, s->sub, buf, sizeof buf, &len) == 0 && len)
        s->rep.reads++;
}

static void hvac_tick(sim_t *s, uint64_t tick)
{
    char line[256];

    sub_read(s);
    if (tick % 50 == 0) {
        /* thermostat: drift toward the setpoint with seeded jitter */
        double jitter = (double)(rnd(s) % 21) / 100.0 - 0.10;

        s->temp += (s->setpoint - s->temp) * 0.1 + jitter;
        actor(s, PID_THERMO, 10);
        snprintf(line, sizeof line, "temp_c:n:%.2f\nac:b:%s\n", s->temp,
                 s->ac ? "true" : "false");
        sim_puts(s, "demo/hvac/status", line);
        snprintf(line, sizeof line, "temp_c:n:%.2f\n", s->temp - 0.7 -
                 (double)(rnd(s) % 10) / 100.0);
        sim_puts(s, "demo/hvac/zone2", line);
    }
    if (tick % 100 == 0) {
        /* controller: reads the status, drives the control object */
        double t = attr_num(s, "demo/hvac/status", "temp_c", 22.0);

        s->ac = t > s->setpoint + 0.3;
        s->fan = t > s->setpoint + 1.0 ? 3 : s->ac ? 2 : 1;
        if (tick && tick % 2000 == 0)       /* a seeded setpoint change now and then */
            s->setpoint = 20.0 + (double)(rnd(s) % 40) / 10.0;
        actor(s, PID_HVAC_CTL, 11);
        snprintf(line, sizeof line, "setpoint_c:n:%.1f\nfan:n:%u\nmode::auto\n",
                 s->setpoint, s->fan);
        sim_puts(s, "demo/hvac/control", line);
    }
}

static const char *const TITLES[] = {"Night Drive", "Solar Wind", "Coffee Break",
                                     "Low Orbit", "Paper Trails"};
static const char *const ARTISTS[] = {"Emil Rottmayer", "Tycho", "Nils Frahm",
                                      "Boards of Canada", "Kiasmos"};

static void media_init(sim_t *s)
{
    stele_node_t *n;

    actor(s, 4100, 10);           /* the simulated steled */

    if (!stele_tree_lookup(s->t, "demo"))
        stele_tree_mkdir(s->t, "demo", 0755, 0, 0, NULL, NULL);
    if (!stele_tree_lookup(s->t, "demo/media"))
        stele_tree_mkdir(s->t, "demo/media", 0755, 0, 0, NULL, NULL);
    if (!stele_tree_lookup(s->t, "demo/media/PlayCurrent")) {
        n = mkobj(s, "demo/media/PlayCurrent");
        release(s, n);
        s->track = (unsigned)(rnd(s) % 5);
        s->media_dur = 8.0 + (double)(rnd(s) % 8);
        s->media_time = 0;
        actor(s, PID_MEDIA, 10);
        {
            char line[300];

            snprintf(line, sizeof line, "title::%s\nartist::%s\nduration:n:%.0f\ntime:n:0\n",
                     TITLES[s->track], ARTISTS[s->track], s->media_dur);
            sim_puts(s, "demo/media/PlayCurrent", line);
        }
    }
}

static void media_tick(sim_t *s, uint64_t tick)
{
    char line[300];

    if (tick % 100 != 0)
        return;
    s->media_time += 1.0;
    actor(s, PID_MEDIA, 10);
    if (s->media_time >= s->media_dur) {
        s->track = (unsigned)(rnd(s) % 5);
        s->media_dur = 8.0 + (double)(rnd(s) % 8);
        s->media_time = 0;
        snprintf(line, sizeof line, "title::%s\nartist::%s\nduration:n:%.0f\ntime:n:0\n",
                 TITLES[s->track], ARTISTS[s->track], s->media_dur);
    } else {
        snprintf(line, sizeof line, "time:n:%.0f\n", s->media_time);
    }
    sim_puts(s, "demo/media/PlayCurrent", line);
}

static void flood_init(sim_t *s)
{
    stele_node_t *n;

    actor(s, 4100, 10);           /* the simulated steled */

    if (!stele_tree_lookup(s->t, "demo"))
        stele_tree_mkdir(s->t, "demo", 0755, 0, 0, NULL, NULL);
    if (!stele_tree_lookup(s->t, "demo/flood"))
        stele_tree_mkdir(s->t, "demo/flood", 0755, 0, 0, NULL, NULL);
    if (!stele_tree_lookup(s->t, "demo/gauge"))
        stele_tree_mkdir(s->t, "demo/gauge", 0755, 0, 0, NULL, NULL);
    if (!stele_tree_lookup(s->t, "demo/flood/bulk")) {
        n = mkobj(s, "demo/flood/bulk");
        release(s, n);
        n = mkobj(s, "demo/gauge/speed");
        release(s, n);
    }
    s->kph = 50;
    s->seq = 0;
    s->last_gauge = 0;
    s->last_gauge_seq = 0;
    if (!s->sub && s->ev) {
        stele_node_t *g = stele_tree_lookup(s->t, "demo/gauge/speed");

        stele_ev_ocb_open(s->ev, s->t, g, "wait,delta,f=kph+seq", PID_GAUGE_SUB, 1, 15,
                          &s->sub);
    }
}

static void flood_tick(sim_t *s, uint64_t tick)
{
    char line[4400];
    static char blob[4097];

    if (tick % 10 == 0) {
        /* flood: a 4096-byte [n] value every 100 ms (virtual), prio 8 */
        char c = (char)('A' + rnd(s) % 26);

        memset(blob, c, 4096);
        blob[4096] = '\0';
        actor(s, PID_FLOOD, 8);
        snprintf(line, sizeof line, "[n]blob::%s\n", blob);
        sim_puts(s, "demo/flood/bulk", line);
    }
    {
        /* gauge publisher: kph and a sequence number every 10 ms, prio 20.
         * Every 257th tick is skipped on purpose, so the subscriber sees
         * sequence gaps to report. */
        s->kph += (double)(rnd(s) % 3) - 1.0;
        if (s->kph < 0)
            s->kph = 0;
        if (s->kph > 120)
            s->kph = 120;
        s->seq++;
        actor(s, PID_GAUGE_PUB, 20);
        if (s->seq % 257 != 0) {
            snprintf(line, sizeof line, "kph:n:%.0f\nseq:n:%llu\n", s->kph,
                     (unsigned long long)s->seq);
            sim_puts(s, "demo/gauge/speed", line);
        }
    }
    /* gauge subscriber: what did the last read report? */
    if (s->sub) {
        static char buf[16384];
        size_t len = 0;

        if (stele_ev_ocb_read(s->ev, s->sub, buf, sizeof buf, &len) == 0 && len) {
            const char *p = strstr(buf, "seq:n:");
            uint64_t sq = p ? strtoull(p + 6, NULL, 10) : 0;

            s->rep.gauge_updates++;
            if (s->last_gauge_seq && sq && sq != s->last_gauge_seq + 1)
                s->rep.gauge_gaps++;
            if (s->last_gauge && s->vnow - s->last_gauge > 20000000ull)
                s->rep.gauge_slow++;
            if (sq)
                s->last_gauge_seq = sq;
            s->last_gauge = s->vnow;
        }
    }
}

static void scen_init(sim_t *s)
{
    if (strcmp(s->o.scenario, "hvac") == 0)
        hvac_init(s);
    else if (strcmp(s->o.scenario, "media") == 0)
        media_init(s);
    else
        flood_init(s);
}

static void scen_tick(sim_t *s, uint64_t tick)
{
    if (strcmp(s->o.scenario, "hvac") == 0)
        hvac_tick(s, tick);
    else if (strcmp(s->o.scenario, "media") == 0)
        media_tick(s, tick);
    else
        flood_tick(s, tick);
}

/* ---- the run ---------------------------------------------------------------- */

int sim_run(const sim_opts_t *o, const stele_ev_sink_t *sinks, size_t nsinks,
            stele_ev_t **ev_out, sim_report_t *rep)
{
    sim_t s;
    uint64_t total_ticks, crash_tick, compact_tick;
    int rc = 0;
    char berr[256] = "";

    if (ev_out)
        *ev_out = NULL;
    if (!o->scenario || (strcmp(o->scenario, "hvac") != 0 &&
                         strcmp(o->scenario, "media") != 0 &&
                         strcmp(o->scenario, "flood") != 0))
        return EINVAL;
    memset(&s, 0, sizeof s);
    s.o = *o;
    s.rng = o->seed ? o->seed : 1;
    s.vnow = (uint64_t)(o->t0 * 1e9);
    s.persist = o->persist_dir != NULL;

    if (nsinks || ev_out) {
        stele_ev_opts_t eo;

        memset(&eo, 0, sizeof eo);
        eo.src = o->label;
        eo.mount = "/pps";
        eo.mode = "sim";
        eo.now_ns = sim_clock;
        eo.now_ctx = &s;
        s.ev = stele_ev_new(&eo);
        if (!s.ev) {
            rc = ENOMEM;
            goto out;
        }
        for (size_t i = 0; i < nsinks; i++) {
            /* the emitter owns the sinks: their close() runs at stele_ev_free */
            rc = stele_ev_add_sink(s.ev, &sinks[i], 1);
            if (rc)
                goto out;
        }
    }
    rc = tree_open(&s);
    if (rc)
        goto out;
    if (s.ev) {
        rc = stele_ev_attach(s.ev, s.t);
        if (rc)
            goto out;
        {
            stele_ev_hello_t h;

            memset(&h, 0, sizeof h);
            h.pid = 4100;               /* the simulated steled */
            h.sync = s.persist ? "group:50" : "off";
            h.dir = o->persist_dir;
            h.boot = 1;
            h.limits = NULL;
            stele_ev_hello(s.ev, &h);
        }
    }
    if (o->bridge) {
        rc = bridge_start(&s, berr, sizeof berr);
        if (rc)
            goto out;
    }

    total_ticks = (uint64_t)(o->duration_s * 100.0);
    crash_tick = total_ticks / 2;
    compact_tick = total_ticks * 8 / 10;
    for (unsigned loop = 0; loop < (o->loops ? o->loops : 1) && !rc; loop++) {
        scen_init(&s);
        for (uint64_t tick = 0; tick < total_ticks; tick++) {
            if (s.persist) {
                if (o->crash && loop == 0 && tick == crash_tick) {
                    rc = sim_crash(&s);
                    if (rc)
                        break;
                    if (s.ev) {
                        rc = stele_ev_attach(s.ev, s.t);
                        if (rc)
                            break;
                    }
                    if (o->bridge) {
                        rc = bridge_start(&s, berr, sizeof berr);
                        if (rc)
                            break;
                    }
                    scen_init(&s);      /* reopen the subscriber on the new tree */
                }
                if (tick == compact_tick)
                    stele_compact(s.t);
                stele_journal_tick(s.t, s.vnow);
                if (tick % 100 == 0)
                    stele_journal_sync(s.t);
            }
            scen_tick(&s, tick);
            if (s.brg) {
                struct timespec ts = {0, TICK_NS};

                sb_bridge_step(s.brg);
                nanosleep(&ts, NULL);   /* a real broker needs real time */
            }
            if (s.ev)
                stele_ev_tick(s.ev);
            s.vnow += TICK_NS;
        }
        if (s.sub) {
            if (s.ev)
                stele_ev_ocb_close(s.ev, s.sub);
            s.sub = NULL;
        }
    }
    if (s.brg) {
        sb_bridge_stats_t st;

        sb_bridge_stats(s.brg, &st);
        s.rep.bridge_published = st.published;
        sb_bridge_stop(s.brg);
        sb_bridge_free(s.brg);
        sb_pps_mem_free(s.pps);
    }
out:
    *rep = s.rep;
    if (s.ev) {
        stele_ev_detach(s.ev);
        if (ev_out)
            *ev_out = s.ev;
        else
            stele_ev_free(s.ev);
    }
    if (s.t) {
        if (s.persist)
            stele_tree_close(s.t);
        else
            stele_tree_free(s.t);
    }
    return rc;
}

/* ---- the record sink --------------------------------------------------------- */

typedef struct rec_sink {
    FILE *f;
    double t0;
    stele_sbuf_t sb;
} rec_sink_t;

static int rec_send(void *ctx, const char *data, size_t len)
{
    rec_sink_t *r = ctx;

    r->sb.len = 0;
    if (srec_event_to_line(data, len, r->t0, &r->sb) != 0)
        return EINVAL;
    fwrite(r->sb.p, 1, r->sb.len, r->f);
    return ferror(r->f) ? EIO : 0;
}

static void rec_close(void *ctx)
{
    rec_sink_t *r = ctx;

    stele_sbuf_free(&r->sb);
    stele_free(r);
}

int sim_record_sink(FILE *f, const char *label, double t0, stele_ev_sink_t *out)
{
    rec_sink_t *r = stele_calloc(sizeof *r);
    srec_header_t h;
    stele_sbuf_t hb;

    if (!r)
        return ENOMEM;
    memset(&h, 0, sizeof h);
    snprintf(h.label, sizeof h.label, "%s", label);
    srec_iso8601(t0, h.created);
    snprintf(h.source, sizeof h.source, "stele-sim");
    h.t0 = t0;
    stele_sbuf_init(&hb);
    srec_put_header(&hb, &h);
    fwrite(hb.p, 1, hb.len, f);
    stele_sbuf_free(&hb);
    r->f = f;
    r->t0 = t0;
    stele_sbuf_init(&r->sb);
    out->ctx = r;
    out->send = rec_send;
    out->close = rec_close;
    return 0;
}
