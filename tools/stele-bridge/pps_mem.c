/* SPDX-License-Identifier: Apache-2.0 */
#include "pps_mem.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "stele/attr.h"
#include "stele/delta.h"
#include "stele/opts.h"
#include "stele/util.h"

typedef struct mem_handle {
    stele_ocb_t *ocb;
    unsigned gen;
    struct mem_handle *next;
} mem_handle_t;

struct sb_pps_mem {
    stele_tree_t *tree;
    char mount[256];
    int down;
    unsigned gen;
    mem_handle_t *handles;
    unsigned nopen, nwrites;
};

sb_pps_mem_t *sb_pps_mem_new(stele_tree_t *tree, const char *mount)
{
    sb_pps_mem_t *m = stele_calloc(sizeof *m);

    if (!m)
        return NULL;
    m->tree = tree;
    snprintf(m->mount, sizeof m->mount, "%s", mount);
    return m;
}

void sb_pps_mem_free(sb_pps_mem_t *m)
{
    while (m->handles) {
        mem_handle_t *h = m->handles;
        m->handles = h->next;
        stele_ocb_close(h->ocb);
        stele_free(h);
    }
    stele_free(m);
}

void sb_pps_mem_set_down(sb_pps_mem_t *m, int down)
{
    if (down && !m->down)
        m->gen++;
    m->down = down;
}

unsigned sb_pps_mem_open_count(const sb_pps_mem_t *m)
{
    return m->nopen;
}

unsigned sb_pps_mem_write_count(const sb_pps_mem_t *m)
{
    return m->nwrites;
}

/* Path below the mount point without the leading slash, or NULL. */
static const char *rel(const sb_pps_mem_t *m, const char *path)
{
    size_t ml = strlen(m->mount);

    if (strncmp(path, m->mount, ml) != 0 || (path[ml] != '/' && path[ml] != '\0'))
        return NULL;
    return path + ml + (path[ml] == '/' ? 1 : 0);
}

static int mem_open(void *ctx, const char *path, const char *opts, void **out)
{
    sb_pps_mem_t *m = ctx;
    const char *r = rel(m, path);
    char dir[1100];
    size_t n;
    stele_node_t *node;
    stele_open_opts_t o;
    stele_ocb_t *ocb = NULL;
    mem_handle_t *h;
    int rc, all = 0;

    if (m->down)
        return ENOENT;
    if (!r || strlen(r) >= sizeof dir)
        return ENOENT;
    strcpy(dir, r);
    n = strlen(dir);
    if (n >= 4 && strcmp(dir + n - 4, ".all") == 0 && (n == 4 || dir[n - 5] == '/')) {
        all = 1;
        dir[n >= 5 ? n - 5 : 0] = '\0';
    }
    node = stele_tree_lookup(m->tree, dir);
    if (!node || node->deleted || node->is_dir != all)
        return node && node->is_dir && !all ? EISDIR : ENOENT;
    rc = stele_parse_opts(opts ? opts : "", &o);
    if (rc)
        return rc;
    rc = stele_ocb_open(m->tree, node, &o, &ocb);
    stele_open_opts_free(&o);
    if (rc)
        return rc;
    h = stele_calloc(sizeof *h);
    if (!h) {
        stele_ocb_close(ocb);
        return ENOMEM;
    }
    h->ocb = ocb;
    h->gen = m->gen;
    h->next = m->handles;
    m->handles = h;
    m->nopen++;
    *out = h;
    return 0;
}

static int mem_read(void *ctx, void *hp, char *buf, size_t cap, size_t *len)
{
    sb_pps_mem_t *m = ctx;
    mem_handle_t *h = hp;

    *len = 0;
    if (m->down || h->gen != m->gen)
        return EIO;
    return stele_ocb_read(h->ocb, buf, cap, len);
}

static void mem_close(void *ctx, void *hp)
{
    sb_pps_mem_t *m = ctx;
    mem_handle_t *h = hp;

    for (mem_handle_t **pp = &m->handles; *pp; pp = &(*pp)->next) {
        if (*pp == h) {
            *pp = h->next;
            break;
        }
    }
    stele_ocb_close(h->ocb);
    stele_free(h);
    m->nopen--;
}

static int mem_ready(void *ctx, void *hp)
{
    sb_pps_mem_t *m = ctx;
    mem_handle_t *h = hp;

    if (m->down || h->gen != m->gen)
        return 1;   /* a failing read is "readable", as on a dead descriptor */
    return stele_ocb_readable(h->ocb);
}

static int mem_fd(void *ctx, void *h)
{
    (void)ctx;
    (void)h;
    return -1;
}

static int mem_write_attr(void *ctx, const char *path, const char *attr, const char *enc,
                          const char *val, size_t vlen)
{
    sb_pps_mem_t *m = ctx;
    const char *r = rel(m, path);
    stele_node_t *node;
    stele_sbuf_t sb;
    stele_wbatch_t b;
    int rc;

    if (m->down)
        return ENOENT;
    node = r ? stele_tree_lookup(m->tree, r) : NULL;
    if (!node || node->deleted || node->is_dir)
        return ENOENT;
    stele_sbuf_init(&sb);
    stele_sbuf_append(&sb, attr, strlen(attr));
    stele_sbuf_putc(&sb, ':');
    stele_sbuf_append(&sb, enc, strlen(enc));
    stele_sbuf_putc(&sb, ':');
    stele_sbuf_append(&sb, val, vlen);
    stele_sbuf_putc(&sb, '\n');
    if (sb.err) {
        stele_sbuf_free(&sb);
        return ENOMEM;
    }
    rc = stele_parse_write(sb.p, sb.len, &m->tree->lim, &b);
    stele_sbuf_free(&sb);
    if (rc)
        return rc;
    rc = stele_apply(m->tree, node, &b, NULL, NULL);
    stele_wbatch_free(&b);
    if (rc == 0)
        m->nwrites++;
    return rc;
}

static int mem_list(void *ctx, const char *dir,
                    void (*cb)(void *user, const char *name, int is_dir), void *user)
{
    sb_pps_mem_t *m = ctx;
    const char *r = rel(m, dir);
    stele_node_t *node;

    if (m->down)
        return ENOENT;
    node = r ? stele_tree_lookup(m->tree, r) : NULL;
    if (!node || node->deleted)
        return ENOENT;
    if (!node->is_dir)
        return ENOTDIR;
    for (stele_node_t *c = node->first_child; c; c = c->next)
        if (c->name[0] != '.' && !c->deleted)
            cb(user, c->name, c->is_dir);
    return 0;
}

static uint64_t mem_change_seq(void *ctx, const char *path, const char *attr)
{
    sb_pps_mem_t *m = ctx;
    const char *r = rel(m, path);
    stele_node_t *node = r ? stele_tree_lookup(m->tree, r) : NULL;
    const stele_attr_t *a;

    if (!node || node->is_dir)
        return 0;
    a = stele_node_attr(node, attr);
    return a ? a->last_seq : 0;
}

static const sb_pps_ops_t mem_ops = {
    .open = mem_open,
    .read = mem_read,
    .close = mem_close,
    .ready = mem_ready,
    .fd = mem_fd,
    .write_attr = mem_write_attr,
    .list = mem_list,
    .change_seq = mem_change_seq,
};

sb_pps_t sb_pps_mem_iface(sb_pps_mem_t *m)
{
    sb_pps_t p = {&mem_ops, m};
    return p;
}
