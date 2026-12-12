/* SPDX-License-Identifier: Apache-2.0 */
/* Resource-manager layer of steled (ARCHITECTURE sections 5 and 6, ROADMAP Day 2).
 * Every handler that touches the tree runs under G.lock. Replies to held reads
 * are collected in a sr_batch_t and sent after the lock is released. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "steled.h"

#define SR_READ_MAX 131072u     /* one read is rendered into at most this much */

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t io_funcs;
static iofunc_attr_t root_attr;
/* IOFUNC_PC_SYNC_IO is what makes iofunc_sync_verify() accept a client fsync(); with no
 * mount structure every fsync() on the mount failed with EINVAL (docs/DECISIONS.md D-105). */
static iofunc_mount_t sr_mount = { .conf = IOFUNC_PC_SYNC_IO };

/* ---- reply batches ------------------------------------------------------- */

int sr_batch_add(sr_batch_t *b, rcvid_t rcvid, int err, char *buf, size_t len)
{
    if (b->n == b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 8;
        sr_reply_t *nr = realloc(b->r, nc * sizeof *nr);
        if (!nr) {
            free(buf);
            MsgError(rcvid, ENOMEM);
            return ENOMEM;
        }
        b->r = nr;
        b->cap = nc;
    }
    b->r[b->n].rcvid = rcvid;
    b->r[b->n].err = err;
    b->r[b->n].buf = buf;
    b->r[b->n].len = len;
    b->n++;
    return 0;
}

void sr_batch_flush(sr_batch_t *b)
{
    for (size_t i = 0; i < b->n; i++) {
        if (b->r[i].err)
            MsgError(b->r[i].rcvid, b->r[i].err);
        else
            MsgReply(b->r[i].rcvid, (int)b->r[i].len, b->r[i].buf, b->r[i].len);
        free(b->r[i].buf);
    }
    free(b->r);
    b->r = NULL;
    b->n = b->cap = 0;
}

/* ---- small helpers ------------------------------------------------------- */

static void actor(resmgr_context_t *ctp, sr_ocb_t *o)
{
    stele_ev_actor(G.ev, (unsigned)ctp->info.pid, (int)ctp->info.priority, o ? o->core : NULL);
}

static const char *lim_key(int rc, const stele_wbatch_t *wb, const stele_node_t *obj)
{
    if (rc == ENAMETOOLONG)
        return "name";
    if (rc == ENFILE)
        return obj && obj->nsubs >= G.tree->lim.opens ? "opens" : "ocbs";
    if (rc == EFBIG) {
        if (wb)
            for (size_t i = 0; i < wb->n; i++)
                if (wb->ops[i].vlen > G.tree->lim.value)
                    return "value";
        return "object";
    }
    if (rc == ENOSPC) {
        if (obj && wb && obj->nattrs + wb->n > G.tree->lim.attrs)
            return "attrs";
        return "mem";
    }
    return NULL;
}

static void note_limit(resmgr_context_t *ctp, const char *key, const char *path, sr_ocb_t *o, int rc)
{
    if (key)
        stele_ev_lim(G.ev, key, path, o ? stele_ev_ocb_id(G.ev, o->core) : 0,
                     (unsigned)ctp->info.pid, rc);
}

static void list_add(sr_ocb_t *o)
{
    o->prev = NULL;
    o->next = G.ocbs;
    if (G.ocbs)
        G.ocbs->prev = o;
    G.ocbs = o;
}

static void list_del(sr_ocb_t *o)
{
    if (o->prev)
        o->prev->next = o->next;
    else
        G.ocbs = o->next;
    if (o->next)
        o->next->prev = o->prev;
}

static void attr_fill(iofunc_attr_t *a, const stele_node_t *n, int kind)
{
    uint32_t type = (kind == SR_DIR) ? S_IFDIR : S_IFREG;
    uint32_t perm = n->mode & 07777;
    uint64_t ns = n->mtime_ns;

    if (kind == SR_NOTIFY)
        perm = 0444;
    a->mode = type | perm;
    a->uid = n->uid;
    a->gid = n->gid;
    a->nlink = (kind == SR_DIR) ? 2 : 1;
    a->inode = (uint64_t)(uintptr_t)n >> 4;
    a->mtime = a->ctime = a->atime = (time_t)(ns / 1000000000u);
    a->nbytes = (kind == SR_OBJ) ? (off_t)stele_render_full(n, NULL, 0) : 0;
}

/* Path below the mount without leading or trailing slashes, options split off. */
static int split_path(const char *in, char *base, size_t cap, const char **opts)
{
    size_t plen;
    const char *o = stele_split_open_path(in, &plen);
    const char *p = in;

    *opts = o ? o : "";
    while (plen && *p == '/') {
        p++;
        plen--;
    }
    while (plen && p[plen - 1] == '/')
        plen--;
    if (plen >= cap)
        return ENAMETOOLONG;
    memcpy(base, p, plen);
    base[plen] = 0;
    return 0;
}

static int client_ids(resmgr_context_t *ctp, uid_t *uid, gid_t *gid)
{
    struct _client_info ci;
    int rc = ConnectClientInfo(ctp->info.scoid, &ci, INT_MAX);

    if (rc == -1)
        return errno;
    *uid = ci.cred.euid;
    *gid = ci.cred.egid;
    return 0;
}

/* ---- waking -------------------------------------------------------------- */

void sr_serve_waiter(sr_ocb_t *o, sr_batch_t *b)
{
    size_t cap, len = 0;
    char *buf;
    int rc;

    if (!o->waiting)
        return;
    cap = o->wsize > SR_READ_MAX ? SR_READ_MAX : o->wsize;
    buf = malloc(cap ? cap : 1);
    if (!buf) {
        o->waiting = 0;
        sr_batch_add(b, o->rcvid, ENOMEM, NULL, 0);
        return;
    }
    if (o->kind == SR_NOTIFY) {
        rc = sr_group_read(o, buf, cap, &len);
    } else {
        o->core->prio = o->wprio;
        rc = stele_ev_ocb_read(G.ev, o->core, buf, cap, &len);
    }
    if (rc == EMSGSIZE || rc) {
        o->waiting = 0;
        free(buf);
        sr_batch_add(b, o->rcvid, rc, NULL, 0);
    } else if (len > 0) {
        o->waiting = 0;
        sr_batch_add(b, o->rcvid, 0, buf, len);
    } else {
        free(buf);
    }
}

void sr_after_change(sr_batch_t *b, stele_wakelist_t *w)
{
    for (size_t i = 0; i < w->n; i++) {
        sr_ocb_t *o = w->ocb[i]->user;
        int was;

        if (!o)
            continue;
        if (o->member)
            sr_group_member_ready(o, b);
        was = o->waiting;
        if (was)
            sr_serve_waiter(o, b);
        if (!was || o->waiting)
            sr_notify_trigger(o);
    }
}

/* ---- open ---------------------------------------------------------------- */

static int sr_open(resmgr_context_t *ctp, io_open_t *msg, void *handle, void *extra)
{
    char base[4096];
    const char *otxt;
    stele_open_opts_t po;
    stele_wakelist_t wake;
    sr_batch_t batch = {0};
    sr_ocb_t *o = NULL;
    stele_node_t *node = NULL;
    sr_group_t *grp = NULL;
    const char *last;
    char *slash;
    int kind, rc, created = 0;
    unsigned ioflag = msg->connect.ioflag;
    uid_t uid = 0;
    gid_t gid = 0;
    int core_open = 0;

    (void)handle;
    (void)extra;
    rc = split_path(msg->connect.path, base, sizeof base, &otxt);
    if (rc)
        return rc;
    rc = stele_parse_opts(otxt, &po);
    if (rc)
        return rc;
    rc = client_ids(ctp, &uid, &gid);
    if (rc) {
        stele_open_opts_free(&po);
        return rc;
    }
    stele_wakelist_init(&wake);

    slash = strrchr(base, '/');
    last = slash ? slash + 1 : base;

    sr_lock();
    if (G.stopping) {
        rc = ENXIO;
        goto out;
    }
    actor(ctp, NULL);
    if (po.has_notify) {
        grp = sr_group_find(po.notify_id, strlen(po.notify_id));
        if (!grp) {
            rc = EINVAL;
            goto out;
        }
    }
    if (strcmp(last, ".all") == 0) {
        kind = SR_ALL;
        if (slash)
            *slash = 0;
        else
            base[0] = 0;
        node = stele_tree_lookup(G.tree, base);
        if (!node || !node->is_dir) {
            rc = ENOENT;
            goto out;
        }
    } else if (strcmp(last, ".notify") == 0) {
        kind = SR_NOTIFY;
        if (slash) {
            rc = ENOENT;
            goto out;
        }
        node = G.tree->root;
        if (G.ngroups >= G.tree->lim.groups) {
            note_limit(ctp, "groups", "/.notify", NULL, ENOSPC);
            rc = ENOSPC;
            goto out;
        }
    } else {
        node = stele_tree_lookup(G.tree, base);
        if (node) {
            if ((ioflag & O_CREAT) && (ioflag & O_EXCL)) {
                rc = EEXIST;
                goto out;
            }
            kind = node->is_dir ? SR_DIR : SR_OBJ;
        } else if (ioflag & O_CREAT) {
            size_t before = G.tree->nobjects;
            unsigned cf = po.nopersist ? STELE_CREATE_NOPERSIST : 0;

            rc = stele_tree_create(G.tree, base, msg->connect.mode & 0777, uid, gid, cf, &wake,
                                   &node);
            if (rc) {
                note_limit(ctp, rc == ENOSPC ? "objects" : lim_key(rc, NULL, NULL), base, NULL, rc);
                goto out;
            }
            created = G.tree->nobjects > before;
            kind = SR_OBJ;
        } else {
            rc = ENOENT;
            goto out;
        }
    }
    if (kind == SR_DIR && (ioflag & (_IO_FLAG_WR | O_TRUNC))) {
        rc = EISDIR;
        goto out;
    }

    o = calloc(1, sizeof *o);
    if (o)
        o->attr = calloc(1, sizeof *o->attr);
    if (!o || !o->attr) {
        rc = ENOMEM;
        goto out;
    }
    IOFUNC_NOTIFY_INIT(o->notify);
    iofunc_attr_init(o->attr, S_IFREG | 0644, NULL, NULL);
    o->attr->mount = &sr_mount;
    attr_fill(o->attr, node, kind);
    /* O_EXCL was checked above against the tree. iofunc_open() would fail it with EEXIST for
     * the object that was just created, because the attribute it sees is always "existing". */
    msg->connect.ioflag &= ~(unsigned)O_EXCL;
    rc = iofunc_open(ctp, msg, o->attr, NULL, NULL);
    if (rc != EOK)
        goto out;

    o->kind = kind;
    if (kind == SR_DIR) {
        o->path = strdup(base);
        if (!o->path) {
            rc = ENOMEM;
            goto out;
        }
    } else if (kind == SR_NOTIFY) {
        o->group = sr_group_new(o);
        if (!o->group) {
            rc = ENOMEM;
            goto out;
        }
    } else {
        rc = stele_ev_ocb_open(G.ev, G.tree, node, otxt, (unsigned)ctp->info.pid,
                               (unsigned)ctp->info.tid, (int)ctp->info.priority, &o->core);
        if (rc) {
            if (rc == ENFILE)
                note_limit(ctp, lim_key(rc, NULL, node), base, NULL, rc);
            goto out;
        }
        core_open = 1;
        o->core->user = o;
        if (kind == SR_OBJ)
            stele_ocb_set_access(o->core, (ioflag & _IO_FLAG_RD) != 0,
                                 (ioflag & _IO_FLAG_WR) != 0, &wake);
    }
    rc = iofunc_ocb_attach(ctp, msg, &o->hdr, o->attr, &io_funcs);
    if (rc != EOK)
        goto out;

    if (kind == SR_OBJ || kind == SR_ALL) {
        if (po.wait)
            o->hdr.ioflag &= ~(unsigned)O_NONBLOCK;
        else
            o->hdr.ioflag |= O_NONBLOCK;
    }
    list_add(o);
    actor(ctp, o);
    if (kind == SR_OBJ) {
        if ((ioflag & O_TRUNC) && (ioflag & _IO_FLAG_WR) && !created) {
            int r2 = stele_truncate(G.tree, node, o->core, &wake);
            (void)r2;
        }
        if (po.nopersist && !created && !node->nopersist)
            stele_tree_set_nopersist(G.tree, node, 1, o->core, &wake);
    }
    if (grp && (kind == SR_OBJ || kind == SR_ALL))
        sr_group_member_attach(o, grp, po.notify_value, &batch);
    sr_after_change(&batch, &wake);
    stele_open_opts_free(&po);
    stele_wakelist_free(&wake);
    sr_unlock();
    sr_batch_flush(&batch);
    return _RESMGR_NPARTS(0);

out:
    if (rc && o) {
        if (core_open)
            stele_ev_ocb_close_w(G.ev, o->core, &wake);
        if (o->group)
            sr_group_free(o->group);
        free(o->path);
        free(o->attr);
        free(o);
    } else if (rc) {
        /* nothing allocated */
    }
    sr_after_change(&batch, &wake);
    stele_open_opts_free(&po);
    stele_wakelist_free(&wake);
    sr_unlock();
    sr_batch_flush(&batch);
    return rc;
}

static int sr_mknod(resmgr_context_t *ctp, io_mknod_t *msg, void *handle, void *reserved)
{
    char base[4096];
    const char *otxt;
    stele_wakelist_t wake;
    sr_batch_t batch = {0};
    uid_t uid = 0;
    gid_t gid = 0;
    int rc;

    (void)handle;
    (void)reserved;
    if (!S_ISDIR(msg->connect.mode))
        return ENOSYS;
    rc = split_path(msg->connect.path, base, sizeof base, &otxt);
    if (rc)
        return rc;
    if (*otxt || !*base)
        return EINVAL;
    if ((rc = client_ids(ctp, &uid, &gid)) != 0)
        return rc;
    stele_wakelist_init(&wake);
    sr_lock();
    actor(ctp, NULL);
    rc = stele_tree_mkdir(G.tree, base, msg->connect.mode & 0777, uid, gid, &wake, NULL);
    if (rc)
        note_limit(ctp, rc == ENOSPC ? "objects" : lim_key(rc, NULL, NULL), base, NULL, rc);
    sr_after_change(&batch, &wake);
    sr_unlock();
    sr_batch_flush(&batch);
    stele_wakelist_free(&wake);
    return rc;
}

static int sr_unlink(resmgr_context_t *ctp, io_unlink_t *msg, void *handle, void *reserved)
{
    char base[4096];
    const char *otxt;
    stele_wakelist_t wake;
    sr_batch_t batch = {0};
    stele_node_t *n;
    struct _client_info ci;
    int rc;

    (void)handle;
    (void)reserved;
    rc = split_path(msg->connect.path, base, sizeof base, &otxt);
    if (rc)
        return rc;
    if (*otxt || !*base)
        return EINVAL;
    if (ConnectClientInfo(ctp->info.scoid, &ci, INT_MAX) == -1)
        return errno;
    stele_wakelist_init(&wake);
    sr_lock();
    actor(ctp, NULL);
    n = stele_tree_lookup(G.tree, base);
    if (!n) {
        rc = ENOENT;
    } else {
        /* write permission on the parent directory, as for a file system */
        stele_node_t *dir = n->parent ? n->parent : G.tree->root;
        iofunc_attr_t pa;

        iofunc_attr_init(&pa, S_IFDIR | (dir->mode & 07777), NULL, NULL);
        pa.uid = dir->uid;
        pa.gid = dir->gid;
        rc = iofunc_check_access(ctp, &pa, S_IWRITE, &ci);
        if (rc == EOK)
            rc = n->is_dir ? stele_tree_rmdir(G.tree, base, &wake)
                           : stele_tree_unlink(G.tree, base, &wake);
    }
    sr_after_change(&batch, &wake);
    sr_unlock();
    sr_batch_flush(&batch);
    stele_wakelist_free(&wake);
    return rc;
}

/* ---- read ---------------------------------------------------------------- */

static int dir_read(resmgr_context_t *ctp, io_read_t *msg, sr_ocb_t *o)
{
    size_t nbytes = msg->i.nbytes, used = 0;
    char *buf;
    stele_node_t *dir;
    uint64_t idx = (uint64_t)o->hdr.offset, i;
    const stele_node_t *c;
    size_t nfixed;
    /* entries: ".", "..", ".all", ".notify" (root only), then the children */
    static const char *const fixed[4] = {".", "..", ".all", ".notify"};

    if (nbytes > 65536)
        nbytes = 65536;
    buf = malloc(nbytes ? nbytes : 1);
    if (!buf)
        return ENOMEM;
    sr_lock();
    dir = stele_tree_lookup(G.tree, o->path);
    if (!dir || !dir->is_dir) {
        sr_unlock();
        free(buf);
        return ENOENT;
    }
    nfixed = dir == G.tree->root ? 4 : 3;
    c = dir->first_child;
    for (uint64_t k = nfixed; k < idx && c; k++)
        c = c->next;
    for (i = idx;; i++) {
        const char *name;
        size_t nl, rl;
        struct dirent *d;

        if (i < nfixed) {
            name = fixed[i];
        } else {
            if (!c)
                break;
            name = c->name;
        }
        nl = strlen(name);
        rl = (offsetof(struct dirent, d_name) + nl + 1 + 7) & ~(size_t)7;
        if (used + rl > nbytes)
            break;
        d = (struct dirent *)(buf + used);
        memset(d, 0, rl);
        d->d_ino = (ino_t)(i + 1);
        d->d_offset = (off_t)(i + 1);
        d->d_reclen = (int16_t)rl;
        d->d_namelen = (int16_t)nl;
        memcpy(d->d_name, name, nl + 1);
        used += rl;
        idx = i + 1;
        if (i >= nfixed)
            c = c->next;
    }
    sr_unlock();
    o->hdr.offset = (off_t)idx;
    if (used)
        resmgr_msgwrite(ctp, buf, used, 0);
    free(buf);
    _IO_SET_READ_NBYTES(ctp, used);
    return _RESMGR_NPARTS(0);
}

static int sr_read(resmgr_context_t *ctp, io_read_t *msg, sr_ocb_t *o)
{
    size_t cap, len = 0;
    char *buf;
    int rc;
    unsigned xt;

    if ((rc = iofunc_read_verify(ctp, msg, &o->hdr, NULL)) != EOK)
        return rc;
    /* SDP 8.0 reads directories with _IO_XTYPE_READDIR (found on the guest, D-58) */
    xt = msg->i.xtype & _IO_XTYPE_MASK;
    if (o->kind == SR_DIR) {
        if (xt != _IO_XTYPE_NONE && xt != _IO_XTYPE_READDIR)
            return ENOSYS;
        return dir_read(ctp, msg, o);
    }
    if (xt != _IO_XTYPE_NONE)
        return ENOSYS;
    cap = msg->i.nbytes > SR_READ_MAX ? SR_READ_MAX : msg->i.nbytes;
    if (cap == 0) {
        _IO_SET_READ_NBYTES(ctp, 0);
        return _RESMGR_NPARTS(0);
    }
    buf = malloc(cap);
    if (!buf)
        return ENOMEM;
    sr_lock();
    if (o->waiting) {
        sr_unlock();
        free(buf);
        return EBUSY;
    }
    actor(ctp, o);
    if (o->kind == SR_NOTIFY) {
        rc = sr_group_read(o, buf, cap, &len);
    } else {
        o->core->prio = (int)ctp->info.priority;
        rc = stele_ev_ocb_read(G.ev, o->core, buf, cap, &len);
    }
    if (rc == 0 && len == 0 && !(o->hdr.ioflag & O_NONBLOCK)) {
        o->waiting = 1;
        o->rcvid = ctp->rcvid;
        o->wsize = msg->i.nbytes;
        o->wprio = (int)ctp->info.priority;
        sr_unlock();
        free(buf);
        return _RESMGR_NOREPLY;
    }
    sr_unlock();
    if (rc == 0 && len > 0)
        resmgr_msgwrite(ctp, buf, len, 0);
    free(buf);
    if (rc)
        return rc;
    _IO_SET_READ_NBYTES(ctp, len);
    return _RESMGR_NPARTS(0);
}

/* ---- write --------------------------------------------------------------- */

static int sr_write(resmgr_context_t *ctp, io_write_t *msg, sr_ocb_t *o)
{
    size_t n = msg->i.nbytes;
    char *buf;
    stele_wbatch_t wb;
    stele_wakelist_t wake;
    sr_batch_t batch = {0};
    stele_node_t *node;
    char path[1024];
    int rc;

    if ((rc = iofunc_write_verify(ctp, msg, &o->hdr, NULL)) != EOK)
        return rc;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    if (o->kind == SR_DIR)
        return EISDIR;
    if (o->kind != SR_OBJ)
        return EINVAL;
    if (n > G.tree->lim.write) {
        sr_lock();
        actor(ctp, o);
        note_limit(ctp, "write", "", o, EFBIG);
        sr_unlock();
        return EFBIG;
    }
    buf = malloc(n ? n : 1);
    if (!buf)
        return ENOMEM;
    if (n && resmgr_msgget(ctp, buf, n, sizeof msg->i) != (int)n) {
        free(buf);
        return EIO;
    }
    stele_wbatch_init(&wb);
    rc = stele_parse_write(buf, n, &G.tree->lim, &wb);
    free(buf);
    if (rc) {
        stele_wbatch_free(&wb);
        if (rc == EFBIG) {
            /* the size of the whole write was checked above, so this is the value limit */
            sr_lock();
            actor(ctp, o);
            stele_node_path(o->core->node, path, sizeof path);
            note_limit(ctp, "value", path, o, rc);
            sr_unlock();
        }
        return rc;
    }
    stele_wakelist_init(&wake);
    sr_lock();
    node = o->core->node;
    if (node->deleted) {
        rc = ENOENT;
    } else {
        actor(ctp, o);
        rc = stele_apply(G.tree, node, &wb, o->core, &wake);
        if (rc) {
            stele_node_path(node, path, sizeof path);
            note_limit(ctp, lim_key(rc, &wb, node), path, o, rc);
        }
    }
    sr_after_change(&batch, &wake);
    sr_unlock();
    sr_batch_flush(&batch);
    stele_wakelist_free(&wake);
    stele_wbatch_free(&wb);
    if (rc)
        return rc;
    _IO_SET_WRITE_NBYTES(ctp, n);
    return _RESMGR_NPARTS(0);
}

/* ---- the rest of the io table -------------------------------------------- */

static int sr_close_ocb(resmgr_context_t *ctp, void *reserved, sr_ocb_t *o)
{
    sr_batch_t batch = {0};
    stele_wakelist_t wake;
    iofunc_attr_t *attr = o->attr;
    int rc;

    stele_wakelist_init(&wake);
    sr_lock();
    list_del(o);
    if (o->member)
        sr_group_member_gone(o, &batch);
    iofunc_notify_remove(ctp, o->notify);
    if (o->core) {
        actor(ctp, NULL);
        o->core->user = NULL;
        stele_ev_ocb_close_w(G.ev, o->core, &wake);
        o->core = NULL;
    }
    if (o->group)
        sr_group_free(o->group);
    free(o->path);
    sr_after_change(&batch, &wake);
    stele_wakelist_free(&wake);
    sr_unlock();
    sr_batch_flush(&batch);
    rc = iofunc_close_ocb_default(ctp, reserved, &o->hdr);
    free(attr);
    return rc;
}

static int sr_stat(resmgr_context_t *ctp, io_stat_t *msg, sr_ocb_t *o)
{
    stele_node_t *n = NULL;

    sr_lock();
    if (o->kind == SR_DIR)
        n = stele_tree_lookup(G.tree, o->path);
    else if (o->kind == SR_NOTIFY)
        n = G.tree->root;
    else if (o->core && !o->core->node->deleted)
        n = o->core->node;
    if (n)
        attr_fill(o->attr, n, o->kind);
    sr_unlock();
    return iofunc_stat_default(ctp, msg, &o->hdr);
}

static int sr_unblock(resmgr_context_t *ctp, io_pulse_t *msg, sr_ocb_t *o)
{
    int hit = 0;

    sr_lock();
    if (o->waiting && o->rcvid == ctp->rcvid) {
        o->waiting = 0;
        hit = 1;
    }
    sr_unlock();
    if (hit)
        return EINTR;
    return iofunc_unblock_default(ctp, msg, &o->hdr);
}

static int sr_space(resmgr_context_t *ctp, io_space_t *msg, sr_ocb_t *o)
{
    stele_wakelist_t wake;
    sr_batch_t batch = {0};
    int rc;

    if ((rc = iofunc_space_verify(ctp, msg, &o->hdr, NULL)) != EOK)
        return rc;
    if (o->kind != SR_OBJ)
        return EINVAL;
    if (msg->i.subtype != F_FREESP || msg->i.start != 0 || msg->i.whence != SEEK_SET)
        return EINVAL;
    stele_wakelist_init(&wake);
    sr_lock();
    actor(ctp, o);
    rc = o->core->node->deleted ? ENOENT : stele_truncate(G.tree, o->core->node, o->core, &wake);
    sr_after_change(&batch, &wake);
    sr_unlock();
    sr_batch_flush(&batch);
    stele_wakelist_free(&wake);
    if (rc)
        return rc;
    msg->o = 0;
    SETIOV(ctp->iov, &msg->o, sizeof msg->o);
    return _RESMGR_NPARTS(1);
}

static int sr_sync(resmgr_context_t *ctp, io_sync_t *msg, sr_ocb_t *o)
{
    int rc;

    if ((rc = iofunc_sync_verify(ctp, msg, &o->hdr)) != EOK)
        return rc;
    sr_lock();
    rc = stele_journal_sync(G.tree);
    sr_unlock();
    return rc;
}

static int sr_chmod(resmgr_context_t *ctp, io_chmod_t *msg, sr_ocb_t *o)
{
    (void)ctp;
    (void)msg;
    (void)o;
    return ENOTSUP;
}

static int sr_chown(resmgr_context_t *ctp, io_chown_t *msg, sr_ocb_t *o)
{
    (void)ctp;
    (void)msg;
    (void)o;
    return ENOTSUP;
}

static int sr_notify(resmgr_context_t *ctp, io_notify_t *msg, sr_ocb_t *o)
{
    return sr_io_notify(ctp, msg, o);
}

/* ---- attach and stop ----------------------------------------------------- */

int sr_resmgr_attach(void)
{
    resmgr_attr_t rattr;

    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 4096;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    connect_funcs.open = sr_open;
    connect_funcs.mknod = sr_mknod;
    connect_funcs.unlink = sr_unlink;
    io_funcs.read = sr_read;
    io_funcs.read64 = sr_read;
    io_funcs.write = sr_write;
    io_funcs.write64 = sr_write;
    io_funcs.close_ocb = sr_close_ocb;
    io_funcs.stat = sr_stat;
    io_funcs.notify = sr_notify;
    io_funcs.notify64 = sr_notify;
    io_funcs.unblock = sr_unblock;
    io_funcs.space = sr_space;
    io_funcs.sync = sr_sync;
    io_funcs.chmod = sr_chmod;
    io_funcs.chown = sr_chown;
    iofunc_attr_init(&root_attr, S_IFDIR | 0755, NULL, NULL);
    root_attr.mount = &sr_mount;
    G.resmgr_id = resmgr_attach(G.dpp, &rattr, G.cfg.mount, _FTYPE_ANY, _RESMGR_FLAG_DIR,
                                &connect_funcs, &io_funcs, &root_attr);
    return G.resmgr_id == -1 ? errno : 0;
}

/* Orderly stop (ARCHITECTURE 12): no new opens, held reads get EINTR. */
void sr_resmgr_stop(void)
{
    resmgr_detach(G.dpp, G.resmgr_id, _RESMGR_DETACH_ALL);
    sr_lock();
    G.stopping = 1;
    for (sr_ocb_t *o = G.ocbs; o; o = o->next)
        if (o->waiting) {
            o->waiting = 0;
            MsgError(o->rcvid, EINTR);
        }
}
