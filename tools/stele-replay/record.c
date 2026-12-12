/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "record.h"

#include <errno.h>
#include <string.h>
#include <time.h>

#include "rec.h"
#include "replay.h"
#include "stele/util.h"

typedef struct sub {
    srec_delta_t *d;
    void *h;
    char *buf;
} sub_t;

static double now_of(const srec_record_opts_t *o)
{
    return o->now_s ? o->now_s(o->now_ctx) : (double)srec_real_ns() / 1e9;
}

/* Directory part of a ".all" path: "/pps/demo/hvac/.all" -> "/pps/demo/hvac". */
static char *dir_of(const char *path)
{
    size_t n = strlen(path);

    if (n >= 4 && strcmp(path + n - 4, ".all") == 0)
        n = n >= 5 ? n - 5 : 0;
    if (n == 0)
        n = 1;
    return stele_strndup(path, n);
}

static void emit_to_file(void *ctx, const char *line, size_t len)
{
    fwrite(line, 1, len, ctx);
}

int srec_record(const srec_record_opts_t *o, FILE *out, srec_record_stats_t *st)
{
    sub_t *subs;
    srec_header_t h;
    stele_sbuf_t sb;
    double t0, deadline;
    int rc = 0, pass = 0;

    memset(st, 0, sizeof *st);
    if (!o->ndirs)
        return EINVAL;
    subs = stele_calloc(o->ndirs * sizeof *subs);
    if (!subs)
        return ENOMEM;
    t0 = o->t0 > 0 ? o->t0 : now_of(o);
    deadline = t0 + o->duration_s;
    memset(&h, 0, sizeof h);
    snprintf(h.label, sizeof h.label, "%s", o->label ? o->label : o->dirs[0]);
    srec_iso8601(t0, h.created);
    snprintf(h.source, sizeof h.source, "stele-replay");
    h.t0 = t0;
    stele_sbuf_init(&sb);
    srec_put_header(&sb, &h);
    if (!sb.err)
        fwrite(sb.p, 1, sb.len, out);
    stele_sbuf_free(&sb);

    for (size_t i = 0; i < o->ndirs && !rc; i++) {
        char *dir = dir_of(o->dirs[i]);
        char *all;
        size_t dl;

        if (!dir) {
            rc = ENOMEM;
            break;
        }
        dl = strlen(dir);
        subs[i].buf = stele_alloc(65536);
        subs[i].d = srec_delta_new(dir, emit_to_file, out);
        all = stele_alloc(dl + 6);
        if (all)
            sprintf(all, "%s%s.all", dir, dl > 1 ? "/" : "");
        if (!subs[i].buf || !subs[i].d || !all)
            rc = ENOMEM;
        else
            rc = o->pps.ops->open(o->pps.ctx, all, "delta", &subs[i].h);
        stele_free(all);
        stele_free(dir);
        if (rc)
            st->err = rc;
    }

    while (!rc) {
        int any = 0;

        for (size_t i = 0; i < o->ndirs; i++) {
            size_t len = 0;
            double dt;

            if (!subs[i].h)
                continue;
            rc = o->pps.ops->read(o->pps.ctx, subs[i].h, subs[i].buf, 65536, &len);
            if (rc) {
                st->err = rc;
                break;
            }
            if (!len)
                continue;
            dt = now_of(o) - t0;
            if (dt < 0)
                dt = 0;
            any = 1;
            st->reads++;
            srec_delta_feed(subs[i].d, subs[i].buf, len, dt);
        }
        if (rc)
            break;
        pass++;
        if (o->between)
            o->between(o->between_ctx, pass);
        if (o->max_passes && pass >= o->max_passes)
            break;
        if (o->duration_s <= 0 && !any)
            break;
        if (o->duration_s > 0 && now_of(o) >= deadline)
            break;
        if (!any) {
            struct timespec ts = {0, 1000000};

            nanosleep(&ts, NULL);
        }
    }

    for (size_t i = 0; i < o->ndirs; i++) {
        st->lines += srec_delta_lines(subs[i].d);
        st->purges += srec_delta_purges(subs[i].d);
        st->bad += srec_delta_bad(subs[i].d);
        if (subs[i].h)
            o->pps.ops->close(o->pps.ctx, subs[i].h);
        srec_delta_free(subs[i].d);
        stele_free(subs[i].buf);
    }
    stele_free(subs);
    return rc;
}
