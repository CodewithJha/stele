/* SPDX-License-Identifier: Apache-2.0 */
#include "stele/util.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "stele/limits.h"

static size_t g_alloc_max;

void stele_limits_default(stele_limits_t *lim)
{
    lim->objects = 4096;
    lim->depth = 16;
    lim->name = STELE_NAME_MAX;
    lim->attrs = 256;
    lim->value = 32 * 1024;
    lim->write = 64 * 1024;
    lim->object = 64 * 1024;
    lim->mem = 64ull * 1024 * 1024;
    lim->backlog_kb = 256;
    lim->backlog_max_kb = 4096;
    lim->backlog_total = 64ull * 1024 * 1024;
    lim->opens = 200;
    lim->ocbs = 2048;
    lim->groups = 256;
    lim->journal_bytes = 4ull * 1024 * 1024;
    lim->journal_records = 65536;
}

static void note(size_t n)
{
    if (n > g_alloc_max)
        g_alloc_max = n;
}

void *stele_alloc(size_t n)
{
    note(n);
    return malloc(n ? n : 1);
}

void *stele_calloc(size_t n)
{
    note(n);
    return calloc(1, n ? n : 1);
}

void *stele_realloc(void *p, size_t n)
{
    note(n);
    return realloc(p, n ? n : 1);
}

void stele_free(void *p)
{
    free(p);
}

char *stele_strndup(const char *s, size_t n)
{
    char *d = stele_alloc(n + 1);
    if (!d)
        return NULL;
    if (n)
        memcpy(d, s, n);
    d[n] = '\0';
    return d;
}

size_t stele_alloc_max(void)
{
    return g_alloc_max;
}

void stele_alloc_max_reset(void)
{
    g_alloc_max = 0;
}

void stele_sbuf_init(stele_sbuf_t *sb)
{
    sb->p = NULL;
    sb->len = 0;
    sb->cap = 0;
    sb->err = 0;
}

void stele_sbuf_free(stele_sbuf_t *sb)
{
    stele_free(sb->p);
    stele_sbuf_init(sb);
}

int stele_sbuf_append(stele_sbuf_t *sb, const void *data, size_t n)
{
    if (sb->err)
        return sb->err;
    if (n == 0)
        return 0;
    if (sb->len + n + 1 > sb->cap) {
        size_t cap = sb->cap ? sb->cap : 64;
        while (cap < sb->len + n + 1)
            cap *= 2;
        char *np = stele_realloc(sb->p, cap);
        if (!np) {
            sb->err = ENOMEM;
            return sb->err;
        }
        sb->p = np;
        sb->cap = cap;
    }
    memcpy(sb->p + sb->len, data, n);
    sb->len += n;
    sb->p[sb->len] = '\0';
    return 0;
}

int stele_sbuf_putc(stele_sbuf_t *sb, char c)
{
    return stele_sbuf_append(sb, &c, 1);
}

void stele_out_put(stele_out_t *o, const void *data, size_t n)
{
    if (n && o->buf && o->pos + n <= o->cap)
        memcpy(o->buf + o->pos, data, n);
    o->pos += n;
}

void stele_out_putc(stele_out_t *o, char c)
{
    stele_out_put(o, &c, 1);
}
