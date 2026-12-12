/* SPDX-License-Identifier: Apache-2.0 */
/* core backend: the portable Stele core in-process, one lock around the tree
 * (the core does not lock; the QNX layer holds tree_lock in the same way). */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "soak.h"
#include "stele/delta.h"
#include "stele/journal.h"
#include "stele/tree.h"

static pthread_mutex_t L = PTHREAD_MUTEX_INITIALIZER;
static stele_tree_t *T;
static sk_core_cfg_t CFG;
static uint64_t compactions_done;

static int open_tree(void)
{
    stele_persist_opts_t po;
    stele_recovery_t info;

    memset(&po, 0, sizeof po);
    po.dir = CFG.persist_dir;
    po.sync = CFG.sync;
    po.group_ms = CFG.group_ms;
    return stele_tree_open(&po, &T, &info);
}

int sk_core_start(const sk_core_cfg_t *cfg)
{
    CFG = *cfg;
    return open_tree();
}

void sk_core_stop(void)
{
    pthread_mutex_lock(&L);
    if (T)
        stele_tree_close(T);
    T = NULL;
    pthread_mutex_unlock(&L);
}

int sk_core_restart(void)
{
    pthread_mutex_lock(&L);
    if (T)
        stele_tree_close(T);
    T = NULL;
    int rc = open_tree();
    pthread_mutex_unlock(&L);
    return rc;
}

int sk_core_compact(void)
{
    int rc;

    pthread_mutex_lock(&L);
    rc = stele_compact(T);
    pthread_mutex_unlock(&L);
    return rc;
}

/* Called by the persist thread of the workload. */
int sk_core_tick(void)
{
    struct timespec ts;
    int rc;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    pthread_mutex_lock(&L);
    rc = stele_journal_tick(T, (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec);
    pthread_mutex_unlock(&L);
    return rc;
}

uint64_t sk_core_compactions(void)
{
    stele_jinfo_t ji;

    pthread_mutex_lock(&L);
    stele_journal_info(T, &ji);
    compactions_done = ji.compactions;
    pthread_mutex_unlock(&L);
    return compactions_done;
}

static int c_mkdir(const char *path)
{
    int rc;

    pthread_mutex_lock(&L);
    rc = stele_tree_mkdir(T, path, 0755, 0, 0, NULL, NULL);
    pthread_mutex_unlock(&L);
    return rc == EEXIST ? 0 : rc;
}

static int c_write(const char *path, const char *text, int create, int sync)
{
    stele_node_t *n = NULL;
    stele_wbatch_t b;
    stele_wakelist_t w;
    int rc;

    pthread_mutex_lock(&L);
    n = stele_tree_lookup(T, path);
    if (!n && create) {
        rc = stele_tree_create(T, path, 0666, 0, 0, 0, NULL, &n);
        if (rc)
            goto out;
    }
    if (!n || n->is_dir) {
        rc = n ? EISDIR : ENOENT;
        goto out;
    }
    rc = stele_parse_write(text, strlen(text), NULL, &b);
    if (rc)
        goto out;
    stele_wakelist_init(&w);
    rc = stele_apply(T, n, &b, NULL, &w);
    stele_wakelist_free(&w);
    stele_wbatch_free(&b);
    if (!rc && sync)
        rc = stele_journal_sync(T);
out:
    pthread_mutex_unlock(&L);
    return rc;
}

static int c_read(const char *path, char *buf, size_t cap, size_t *len)
{
    stele_node_t *n;
    int rc = 0;

    pthread_mutex_lock(&L);
    n = stele_tree_lookup(T, path);
    if (!n || n->is_dir) {
        rc = n ? EISDIR : ENOENT;
    } else {
        size_t need = stele_render_full(n, buf, cap);

        if (need > cap)
            rc = EMSGSIZE;
        else
            *len = need;
    }
    pthread_mutex_unlock(&L);
    return rc;
}

static int c_unlink(const char *path)
{
    int rc;

    pthread_mutex_lock(&L);
    rc = stele_tree_unlink(T, path, NULL);
    pthread_mutex_unlock(&L);
    return rc;
}

static int c_list(const char *path, void (*cb)(void *, const char *), void *ctx)
{
    stele_node_t *d;
    int rc = 0;

    pthread_mutex_lock(&L);
    d = stele_tree_lookup(T, path);
    if (!d || !d->is_dir)
        rc = ENOENT;
    else
        for (stele_node_t *c = d->first_child; c; c = c->next)
            cb(ctx, c->name);
    pthread_mutex_unlock(&L);
    return rc;
}

static void *c_sub_open(const char *path, int passive)
{
    stele_node_t *n;
    stele_open_opts_t o;
    stele_ocb_t *ocb = NULL;
    int rc;

    if (stele_parse_opts(passive ? "delta" : "wait,delta", &o) != 0)
        return NULL;
    char dir[SK_PATHMAX];
    size_t len = strlen(path);

    /* "<dir>/.all" is a name the QNX layer resolves; in the core it is the directory */
    snprintf(dir, sizeof dir, "%s", path);
    if (len > 5 && strcmp(path + len - 5, "/.all") == 0)
        dir[len - 5] = 0;
    pthread_mutex_lock(&L);
    n = stele_tree_lookup(T, dir);
    rc = n ? stele_ocb_open(T, n, &o, &ocb) : ENOENT;
    pthread_mutex_unlock(&L);
    return rc ? NULL : ocb;
}

static long c_sub_read(void *sub, char *buf, size_t cap, int timeout_ms)
{
    stele_ocb_t *o = sub;
    int waited = 0;

    for (;;) {
        size_t n = 0;
        int rc = 0, ready;

        pthread_mutex_lock(&L);
        ready = stele_ocb_readable(o);
        if (ready)
            rc = stele_ocb_read(o, buf, cap, &n);
        pthread_mutex_unlock(&L);
        if (ready)
            return rc ? -(long)rc : (long)n;
        if (waited >= timeout_ms)
            return 0;
        sk_usleep(5000);
        waited += 5;
    }
}

static void c_sub_close(void *sub)
{
    pthread_mutex_lock(&L);
    stele_ocb_close(sub);
    pthread_mutex_unlock(&L);
}

const sk_backend_t sk_core_backend = { "core", c_mkdir, c_write, c_read, c_unlink, c_list,
                                       c_sub_open, c_sub_read, c_sub_close };
