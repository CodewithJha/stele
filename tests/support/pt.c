/* SPDX-License-Identifier: Apache-2.0 */
#include "pt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const uint8_t pt_worked_example[71] = {
    0x53, 0x52, 0x45, 0x43, 0x01, 0x05, 0x00, 0x00, 0x27, 0x00, 0x00, 0x00, 0xb4, 0x04, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x15, 0xcd, 0x06, 0x78, 0xd4, 0xe9, 0xee, 0x18, 0x10, 0x00, 0x64, 0x65,
    0x6d, 0x6f, 0x2f, 0x68, 0x76, 0x61, 0x63, 0x2f, 0x73, 0x74, 0x61, 0x74, 0x75, 0x73, 0x01, 0x00,
    0x01, 0x06, 0x00, 0x74, 0x65, 0x6d, 0x70, 0x5f, 0x63, 0x01, 0x6e, 0x04, 0x00, 0x00, 0x00, 0x32,
    0x32, 0x2e, 0x30, 0xed, 0x70, 0x85, 0xf2,
};

void pt_event(void *ctx, const stele_pevent_t *ev)
{
    evlog_t *l = ctx;
    switch (ev->kind) {
    case STELE_PEV_J:
        l->j++;
        break;
    case STELE_PEV_CP:
        l->cp++;
        l->last_cp = *ev;
        break;
    case STELE_PEV_RC:
        l->rc++;
        l->last_rc = *ev;
        break;
    case STELE_PEV_ERR:
        l->err++;
        l->last_err = *ev;
        l->last_err.op = NULL;
        l->last_err.text = NULL;
        snprintf(l->last_err_op, sizeof l->last_err_op, "%s", ev->op);
        break;
    }
}

uint64_t pt_clock(void *ctx)
{
    evlog_t *l = ctx;
    return l->clock += 1000;
}

void pt_opts(stele_persist_opts_t *o, ffs_t *f, evlog_t *ev, int sync)
{
    memset(o, 0, sizeof *o);
    o->dir = PT_DIR;
    o->fs = ffs_ops(f);
    o->sync = sync;
    o->group_ms = 50;
    o->now_ns = pt_clock;
    o->now_ctx = ev;
    o->on_event = pt_event;
    o->event_ctx = ev;
    if (ev && !ev->clock)
        ev->clock = 1796630400000000000ull;
}

int pt_open(ffs_t *f, int sync, int rescue, evlog_t *ev, stele_tree_t **t,
            stele_recovery_t *info)
{
    stele_persist_opts_t o;
    pt_opts(&o, f, ev, sync);
    o.rescue = rescue;
    return stele_tree_open(&o, t, info);
}

int pt_steps(wl_t *w, stele_tree_t *t, ffs_t *f, int n, jlog_t *jl)
{
    int target = wl_acked(w) + n, failed = 0;
    while (wl_acked(w) < target) {
        uint64_t before = t->last_seq;
        int rc = wl_step(w, t);
        if (rc) {
            failed++;
            if (failed > 1000)
                break;
            continue;
        }
        if (jl && t->last_seq != before) {
            jl->end[jl->n + 1] = ffs_size(f, PT_DIR "/journal");
            jl->proj[jl->n + 1] = wl_acked(w);
            jl->n++;
        }
    }
    return failed;
}

char *pt_recover_dump(const ffs_t *f, int mode, uint64_t seed, int sync, int rescue,
                      stele_recovery_t *info, int *err)
{
    ffs_t *c = ffs_clone(f, mode, seed);
    evlog_t ev;
    stele_tree_t *t = NULL;
    memset(&ev, 0, sizeof ev);
    int rc = pt_open(c, sync, rescue, &ev, &t, info);
    if (err)
        *err = rc;
    char *d = NULL;
    if (rc == 0) {
        d = tree_dump(t);
        stele_tree_abandon(t);
    }
    ffs_free(c);
    return d;
}

int pt_find_proj(const wl_t *w, const char *text, int lo, int hi)
{
    for (int i = lo; i <= hi && i <= wl_acked(w); i++)
        if (strcmp(wl_proj(w, i), text) == 0)
            return i;
    return -1;
}
