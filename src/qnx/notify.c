/* SPDX-License-Identifier: Apache-2.0 */
/* ionotify(), poll() and select() support, and .notify groups
 * (ARCHITECTURE 6.4, PPS-COMPAT C-28, C-29, C-34). tree_lock is held by every
 * caller except sr_io_notify, which takes it itself. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "steled.h"

int sr_readable(sr_ocb_t *o)
{
    switch (o->kind) {
    case SR_NOTIFY:
        return !o->first_done || (o->group && o->group->qlen > 0);
    case SR_OBJ:
    case SR_ALL:
        return o->core && stele_ocb_readable(o->core);
    default:
        return 1;
    }
}

int sr_io_notify(resmgr_context_t *ctp, io_notify_t *msg, sr_ocb_t *o)
{
    int trig = _NOTIFY_COND_OUTPUT;    /* writes never wait for buffer space */
    int rc;

    sr_lock();
    if (sr_readable(o))
        trig |= _NOTIFY_COND_INPUT;
    rc = iofunc_notify(ctp, msg, o->notify, trig, NULL, NULL);
    sr_unlock();
    return rc;
}

void sr_notify_trigger(sr_ocb_t *o)
{
    iofunc_notify_trigger(o->notify, 1, IOFUNC_NOTIFY_INPUT);
}

/* ---- groups -------------------------------------------------------------- */

sr_group_t *sr_group_new(sr_ocb_t *owner)
{
    sr_group_t *g = calloc(1, sizeof *g);

    if (!g)
        return NULL;
    g->id = ++G.next_group;
    g->owner = owner;
    G.ngroups++;
    return g;
}

sr_group_t *sr_group_find(const char *id, size_t len)
{
    char want[32];

    if (len >= sizeof want)
        return NULL;
    memcpy(want, id, len);
    want[len] = 0;
    for (sr_ocb_t *o = G.ocbs; o; o = o->next) {
        char have[32];

        if (o->kind != SR_NOTIFY || !o->group)
            continue;
        snprintf(have, sizeof have, "%u", o->group->id);
        if (strcmp(have, want) == 0)
            return o->group;
    }
    return NULL;
}

void sr_group_free(sr_group_t *g)
{
    for (sr_ocb_t *o = G.ocbs; o; o = o->next)
        if (o->member == g)
            o->member = NULL;
    if (g->owner)
        g->owner->group = NULL;
    G.ngroups--;
    free(g->q);
    free(g);
}

static void push(sr_group_t *g, const char *sign, const char *value, sr_batch_t *b)
{
    char line[320];
    int n = snprintf(line, sizeof line, "%s%u:%s\n", sign, g->id, value);
    size_t l;

    if (n < 0 || (size_t)n >= sizeof line)
        return;
    l = (size_t)n;
    if (g->qlen + l > g->qcap) {
        size_t nc = g->qcap ? g->qcap * 2 : 512;
        char *nq;

        while (nc < g->qlen + l)
            nc *= 2;
        nq = realloc(g->q, nc);
        if (!nq)
            return;
        g->q = nq;
        g->qcap = nc;
    }
    memcpy(g->q + g->qlen, line, l);
    g->qlen += l;
    if (g->owner->waiting)
        sr_serve_waiter(g->owner, b);
    else
        sr_notify_trigger(g->owner);
}

void sr_group_member_ready(sr_ocb_t *m, sr_batch_t *b)
{
    if (m->member)
        push(m->member, "", m->mvalue, b);
}

void sr_group_member_attach(sr_ocb_t *m, sr_group_t *g, const char *value, sr_batch_t *b)
{
    m->member = g;
    snprintf(m->mvalue, sizeof m->mvalue, "%s", value);
    if (m->core && stele_ocb_readable(m->core))
        push(g, "", m->mvalue, b);
}

void sr_group_member_gone(sr_ocb_t *m, sr_batch_t *b)
{
    if (m->member)
        push(m->member, "-", m->mvalue, b);
    m->member = NULL;
}

int sr_group_read(sr_ocb_t *o, char *buf, size_t cap, size_t *len)
{
    sr_group_t *g = o->group;
    size_t used = 0;

    *len = 0;
    if (!g)
        return EBADF;
    if (!o->first_done) {
        int n = snprintf(buf, cap, "%u\n", g->id);

        if (n < 0 || (size_t)n > cap)
            return EMSGSIZE;
        o->first_done = 1;
        *len = (size_t)n;
        return 0;
    }
    while (used < g->qlen) {
        char *nl = memchr(g->q + used, '\n', g->qlen - used);
        size_t l = nl ? (size_t)(nl - (g->q + used)) + 1 : g->qlen - used;

        if (used + l > cap) {
            if (used == 0)
                return EMSGSIZE;
            break;
        }
        memcpy(buf + used, g->q + used, l);
        used += l;
    }
    memmove(g->q, g->q + used, g->qlen - used);
    g->qlen -= used;
    *len = used;
    return 0;
}
