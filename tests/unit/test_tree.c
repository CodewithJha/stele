/* SPDX-License-Identifier: Apache-2.0 */
/* T-UNIT-004 to T-UNIT-006: tree.c */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../support/helpers.h"
#include "../tap.h"
#include "stele/tree.h"

static stele_node_t *mkobj(stele_tree_t *t, const char *path)
{
    stele_node_t *n = NULL;
    if (stele_tree_create(t, path, 0644, 1, 2, 0, NULL, &n) != 0)
        return NULL;
    return n;
}

static void unit_004(void)
{
    T_BEGIN("T-UNIT-004", "tree: create, delete, lookup, depth and name limits");
    stele_tree_t *t = stele_tree_new(NULL);
    stele_node_t *d, *o;

    CHECK_EQ(stele_tree_mkdir(t, "demo", 0755, 10, 20, NULL, &d), 0);
    CHECK_EQ(stele_tree_mkdir(t, "demo/hvac", 0755, 10, 20, NULL, NULL), 0);
    CHECK_EQ(stele_tree_create(t, "demo/hvac/status", 0640, 10, 20, 0, NULL, &o), 0);
    CHECK(o && !o->is_dir && o->mode == 0640 && o->uid == 10 && o->gid == 20);
    CHECK(stele_tree_lookup(t, "demo/hvac/status") == o);
    CHECK(stele_tree_lookup(t, "/demo/hvac/status") == o);
    CHECK(stele_tree_lookup(t, "") == stele_tree_root(t));
    CHECK(stele_tree_lookup(t, "demo/nope") == NULL);
    CHECK(stele_tree_lookup(t, "demo/hvac/status/x") == NULL);
    char pbuf[64];
    CHECK_EQ(stele_node_path(o, pbuf, sizeof pbuf), 16);
    CHECK_STR(pbuf, "demo/hvac/status");

    /* error cases */
    CHECK_EQ(stele_tree_mkdir(t, "demo", 0755, 0, 0, NULL, NULL), EEXIST);
    CHECK_EQ(stele_tree_create(t, "demo/hvac/status", 0, 0, 0, STELE_CREATE_EXCL, NULL, NULL), EEXIST);
    stele_node_t *again = NULL;
    CHECK_EQ(stele_tree_create(t, "demo/hvac/status", 0, 0, 0, 0, NULL, &again), 0);
    CHECK(again == o);
    CHECK_EQ(stele_tree_create(t, "demo/hvac", 0, 0, 0, 0, NULL, NULL), EISDIR);
    CHECK_EQ(stele_tree_create(t, "nodir/x", 0, 0, 0, 0, NULL, NULL), ENOENT);
    CHECK_EQ(stele_tree_create(t, "demo/hvac/status/x", 0, 0, 0, 0, NULL, NULL), ENOTDIR);
    CHECK_EQ(stele_tree_create(t, "", 0, 0, 0, 0, NULL, NULL), EINVAL);
    CHECK_EQ(stele_tree_create(t, "demo/", 0, 0, 0, 0, NULL, NULL), EINVAL);
    CHECK_EQ(stele_tree_create(t, ".all", 0, 0, 0, 0, NULL, NULL), EINVAL);
    CHECK_EQ(stele_tree_create(t, "demo/.hidden", 0, 0, 0, 0, NULL, NULL), EINVAL);
    CHECK_EQ(stele_tree_create(t, "a@b", 0, 0, 0, 0, NULL, NULL), EINVAL);
    CHECK_EQ(stele_tree_create(t, "a?b", 0, 0, 0, 0, NULL, NULL), EINVAL);
    CHECK_EQ(stele_tree_rmdir(t, "demo/hvac", NULL), ENOTEMPTY);
    CHECK_EQ(stele_tree_rmdir(t, "demo/hvac/status", NULL), ENOTDIR);
    CHECK_EQ(stele_tree_unlink(t, "demo/hvac", NULL), EISDIR);
    CHECK_EQ(stele_tree_unlink(t, "demo/none", NULL), ENOENT);
    CHECK_EQ(stele_tree_rmdir(t, "", NULL), EBUSY);

    /* delete */
    CHECK_EQ(stele_tree_unlink(t, "demo/hvac/status", NULL), 0);
    CHECK(stele_tree_lookup(t, "demo/hvac/status") == NULL);
    CHECK_EQ(stele_tree_rmdir(t, "demo/hvac", NULL), 0);
    CHECK_EQ(stele_tree_rmdir(t, "demo", NULL), 0);
    CHECK_EQ(t->nobjects, 0);
    CHECK_EQ(t->ndirs, 0);

    /* depth: 16 components allowed, 17 not */
    char path[512] = "";
    int ok = 1;
    for (int i = 1; i <= 15; i++) {
        strcat(path, i > 1 ? "/d" : "d");
        char num[8];
        snprintf(num, sizeof num, "%d", i);
        strcat(path, num);
        ok &= stele_tree_mkdir(t, path, 0755, 0, 0, NULL, NULL) == 0;
    }
    CHECK(ok);
    char leaf[600];
    snprintf(leaf, sizeof leaf, "%s/leaf", path);   /* 16th component */
    CHECK_EQ(stele_tree_create(t, leaf, 0, 0, 0, 0, NULL, NULL), 0);
    char deep[600];
    snprintf(deep, sizeof deep, "%s/d16", path);
    CHECK_EQ(stele_tree_mkdir(t, deep, 0755, 0, 0, NULL, NULL), 0);   /* 16th */
    snprintf(deep, sizeof deep, "%s/d16/x", path);                    /* 17th */
    CHECK_EQ(stele_tree_create(t, deep, 0, 0, 0, 0, NULL, NULL), ENAMETOOLONG);
    CHECK_EQ(stele_tree_mkdir(t, deep, 0755, 0, 0, NULL, NULL), ENAMETOOLONG);

    /* name length: 255 allowed, 256 not */
    char name[300];
    memset(name, 'n', 255);
    name[255] = 0;
    CHECK_EQ(stele_tree_create(t, name, 0, 0, 0, 0, NULL, NULL), 0);
    memset(name, 'm', 256);
    name[256] = 0;
    CHECK_EQ(stele_tree_create(t, name, 0, 0, 0, 0, NULL, NULL), ENAMETOOLONG);
    stele_tree_free(t);

    /* object limit and many children (hash growth) */
    t = stele_tree_new(NULL);
    int made = 0;
    char p[32];
    for (int i = 0; i < 4096; i++) {
        snprintf(p, sizeof p, "obj%d", i);
        made += stele_tree_create(t, p, 0, 0, 0, 0, NULL, NULL) == 0;
    }
    CHECK_EQ(made, 4096);
    CHECK_EQ(stele_tree_create(t, "obj4096", 0, 0, 0, 0, NULL, NULL), ENOSPC);
    int found = 0;
    for (int i = 0; i < 4096; i++) {
        snprintf(p, sizeof p, "obj%d", i);
        found += stele_tree_lookup(t, p) != NULL;
    }
    CHECK_EQ(found, 4096);
    CHECK_EQ(stele_tree_unlink(t, "obj17", NULL), 0);
    CHECK_EQ(stele_tree_create(t, "obj4096", 0, 0, 0, 0, NULL, NULL), 0);
    stele_tree_free(t);

    stele_limits_t lim;
    stele_limits_default(&lim);
    lim.objects = 2;
    lim.depth = 2;
    lim.name = 4;
    t = stele_tree_new(&lim);
    CHECK_EQ(stele_tree_create(t, "a", 0, 0, 0, 0, NULL, NULL), 0);
    CHECK_EQ(stele_tree_create(t, "b", 0, 0, 0, 0, NULL, NULL), 0);
    CHECK_EQ(stele_tree_create(t, "c", 0, 0, 0, 0, NULL, NULL), ENOSPC);
    CHECK_EQ(stele_tree_create(t, "toolong", 0, 0, 0, 0, NULL, NULL), ENAMETOOLONG);
    CHECK_EQ(stele_tree_mkdir(t, "x", 0, 0, 0, NULL, NULL), 0);
    CHECK_EQ(stele_tree_mkdir(t, "x/y", 0, 0, 0, NULL, NULL), 0);
    CHECK_EQ(stele_tree_mkdir(t, "x/y/z", 0, 0, 0, NULL, NULL), ENAMETOOLONG);
    stele_tree_free(t);
    T_END();
}

static void unit_005(void)
{
    T_BEGIN("T-UNIT-005", "tree: merge semantics, deletion, truncation, version counter");
    stele_tree_t *t = stele_tree_new(NULL);
    stele_node_t *o = mkobj(t, "status");
    CHECK_EQ(o->version, 0);
    CHECK_STR(th_render(o), "@status\n");

    CHECK_EQ(th_write(t, o, "a:n:1\nb::two\n"), 0);
    CHECK_EQ(o->version, 1);
    CHECK_STR(th_render(o), "@status\na:n:1\nb::two\n");

    /* merge: replace a, keep b, add c */
    CHECK_EQ(th_write(t, o, "a:n:2\nc:json:{}\n"), 0);
    CHECK_EQ(o->version, 2);
    CHECK_STR(th_render(o), "@status\na:n:2\nb::two\nc:json:{}\n");

    /* the encoding is replaced together with the value */
    CHECK_EQ(th_write(t, o, "b:c:x\n"), 0);
    CHECK_STR(th_attr(o, "b"), "x");
    CHECK_STR(stele_node_attr(o, "b")->enc, "c");

    /* delete */
    CHECK_EQ(th_write(t, o, "-a\n"), 0);
    CHECK(stele_node_attr(o, "a") == NULL);
    CHECK_EQ(o->nattrs, 2);
    uint64_t v = o->version;
    CHECK_EQ(th_write(t, o, "-nothere\n"), 0);   /* deleting a missing attribute is a no-op */
    CHECK_EQ(o->version, v);
    CHECK_EQ(th_write(t, o, ""), 0);              /* empty write too */
    CHECK_EQ(o->version, v);

    /* set then delete within one write: net effect none, no stale attribute */
    CHECK_EQ(th_write(t, o, "tmp::1\n-tmp\n"), 0);
    CHECK(stele_node_attr(o, "tmp") == NULL);

    /* a failed batch changes nothing, including earlier valid lines */
    uint64_t v2 = o->version;
    char before[256];
    snprintf(before, sizeof before, "%s", th_render(o));
    CHECK_EQ(th_write(t, o, "ok::1\nbad name::2\n"), EINVAL);
    CHECK_STR(th_render(o), before);
    CHECK_EQ(o->version, v2);
    CHECK_EQ(th_write(t, o, "@other\nx::1\n"), EINVAL);   /* @name of another object */
    CHECK_STR(th_render(o), before);
    CHECK_EQ(th_write(t, o, "@status\nx::1\n"), 0);        /* own name is accepted */
    CHECK_STR(th_attr(o, "x"), "1");

    /* truncate */
    uint64_t v3 = o->version;
    CHECK_EQ(stele_truncate(t, o, NULL, NULL), 0);
    CHECK_EQ(o->nattrs, 0);
    CHECK_STR(th_render(o), "@status\n");
    CHECK_EQ(o->version, v3 + 1);
    CHECK_EQ(t->mem_used, 0);
    CHECK_EQ(th_write(t, o, "p::1\n"), 0);
    CHECK_EQ(o->version, v3 + 2);

    /* version counter: one per applied write, not per line */
    stele_node_t *o2 = mkobj(t, "v");
    for (int i = 1; i <= 10; i++) {
        char w[64];
        snprintf(w, sizeof w, "a:n:%d\nb:n:%d\n", i, i);
        CHECK_EQ(th_write(t, o2, w), 0);
        CHECK_EQ(o2->version, (uint64_t)i);
    }

    /* qualifiers [n] and [-n] */
    stele_node_t *q = mkobj(t, "q");
    CHECK_EQ(th_write(t, q, "p::1\n[n]tmp:n:5\n"), 0);
    CHECK_STR(th_render(q), "@q\np::1\n[n]tmp:n:5\n");
    CHECK_EQ(th_write(t, q, "tmp:n:6\n"), 0);                 /* no prefix keeps the qualifier */
    CHECK(stele_node_attr(q, "tmp")->qual & STELE_Q_N);
    CHECK_EQ(th_write(t, q, "[-n]tmp:n:7\n"), 0);
    CHECK(!(stele_node_attr(q, "tmp")->qual & STELE_Q_N));
    CHECK_STR(th_render(q), "@q\np::1\ntmp:n:7\n");
    CHECK_EQ(th_write(t, q, "[n]@q\n"), 0);
    CHECK_EQ(q->nopersist, 1);
    CHECK_STR(th_render(q), "[n]@q\np::1\ntmp:n:7\n");
    CHECK_EQ(th_write(t, q, "[-n]@q\n"), 0);
    CHECK_EQ(q->nopersist, 0);
    CHECK_EQ(stele_tree_set_nopersist(t, q, 1, NULL, NULL), 0);
    CHECK_EQ(q->nopersist, 1);

    /* limits: attrs, value, object size, mem, write size */
    stele_limits_t lim;
    stele_limits_default(&lim);
    lim.attrs = 3;
    stele_tree_t *t2 = stele_tree_new(&lim);
    stele_node_t *l = mkobj(t2, "l");
    CHECK_EQ(th_write(t2, l, "a::1\nb::2\nc::3\n"), 0);
    CHECK_EQ(th_write(t2, l, "d::4\n"), ENOSPC);
    CHECK_EQ(th_write(t2, l, "a::9\n"), 0);                    /* replacing is fine */
    CHECK_EQ(th_write(t2, l, "-a\nd::4\n"), 0);               /* delete frees a slot within the batch */
    CHECK_EQ(l->nattrs, 3);
    stele_tree_free(t2);

    stele_tree_t *t3 = stele_tree_new(NULL);
    stele_node_t *big = mkobj(t3, "big");
    char *w = malloc(70000);
    memcpy(w, "a::", 3);
    memset(w + 3, 'x', 32768);
    w[3 + 32768] = '\n';
    w[3 + 32769] = 0;
    CHECK_EQ(th_write(t3, big, w), 0);                          /* exactly 32 KiB */
    w[3 + 32768] = 'x';
    w[3 + 32769] = '\n';
    w[3 + 32770] = 0;
    CHECK_EQ(th_write(t3, big, w), EFBIG);                      /* 32 KiB + 1 */
    CHECK_EQ(th_write(t3, big, "b::"), 0);
    memcpy(w, "c::", 3);
    memset(w + 3, 'y', 32768);
    w[3 + 32768] = '\n';
    w[3 + 32769] = 0;
    CHECK_EQ(th_write(t3, big, w), EFBIG);                      /* object would exceed 64 KiB */
    CHECK(stele_node_attr(big, "c") == NULL);
    CHECK_EQ(stele_tree_set_nopersist(t3, big, 1, NULL, NULL), 0);
    free(w);
    stele_tree_free(t3);

    lim.attrs = 256;
    lim.mem = 100;
    t3 = stele_tree_new(&lim);
    stele_node_t *m = mkobj(t3, "m");
    CHECK_EQ(th_write(t3, m, "a::0123456789\n"), 0);
    CHECK_EQ(th_write(t3, m, "b::0123456789012345678901234567890123456789012345678901234567890123456789\n"), 0);
    CHECK_EQ(th_write(t3, m, "c::0123456789012345678901234567890123456789\n"), ENOSPC);
    CHECK_EQ(th_write(t3, m, "-b\nc::0123456789012345678901234567890123456789\n"), 0);
    stele_tree_free(t3);

    lim.mem = 64 * 1024 * 1024;
    lim.write = 20;
    t3 = stele_tree_new(&lim);
    stele_node_t *wl = mkobj(t3, "w");
    CHECK_EQ(th_write(t3, wl, "a::12345678901234567890\n"), EFBIG);
    CHECK_EQ(th_write(t3, wl, "a::1234567890123456\n"), 0);
    stele_tree_free(t3);

    /* journal hook sees only the persistent projection */
    th_rec_log_t log;
    memset(&log, 0, sizeof log);
    stele_tree_t *t4 = stele_tree_new(NULL);
    stele_tree_set_hooks(t4, th_jhook, &log, NULL, NULL);
    stele_node_t *j = mkobj(t4, "j");
    CHECK_EQ(th_write(t4, j, "a:n:1\n[n]b:n:2\nc::3\n"), 0);
    CHECK_EQ(th_write(t4, j, "b:n:3\n"), 0);       /* non-persistent attribute only: no record */
    CHECK_EQ(th_write(t4, j, "[n]a:n:4\n"), 0);    /* persistent -> non-persistent: delete */
    CHECK_EQ(th_write(t4, j, "[-n]b:n:5\n"), 0);   /* non-persistent -> persistent: set */
    CHECK_EQ(th_write(t4, j, "-c\n"), 0);
    CHECK_EQ(th_write(t4, j, "-a\n"), 0);          /* a is non-persistent: nothing to journal */
    CHECK_EQ(stele_truncate(t4, j, NULL, NULL), 0);
    CHECK_EQ(th_write(t4, j, "x::1\n"), 0);
    CHECK_EQ(stele_tree_set_nopersist(t4, j, 1, NULL, NULL), 0);
    CHECK_EQ(th_write(t4, j, "y::1\n"), 0);        /* object is non-persistent: no record */
    CHECK_EQ(stele_truncate(t4, j, NULL, NULL), 0);
    CHECK_EQ(th_write(t4, j, "z::1\n[n]w::2\n"), 0);
    CHECK_EQ(stele_tree_set_nopersist(t4, j, 0, NULL, NULL), 0);   /* back: image */
    CHECK_EQ(stele_tree_unlink(t4, "j", NULL), 0);
    const char *want[] = {
        "OBJ_CREATE j",
        "WRITE j [S a:n:1] [S c::3]",
        "WRITE j [D a]",
        "WRITE j [S b:n:5]",
        "WRITE j [D c]",
        "TRUNCATE j",
        "WRITE j [S x::1]",
        "OBJ_NOPERSIST j",
        "OBJ_IMAGE j [S z::1]",
        "OBJ_DELETE j",
    };
    CHECK_EQ(log.n, 10);
    for (int i = 0; i < log.n && i < 10; i++) {
        if (strcmp(log.lines[i], want[i]) != 0)
            T_DIAG("record %d: '%s' expected '%s'", i, log.lines[i], want[i]);
        CHECK_STR(log.lines[i], want[i]);
    }

    /* a failing journal leaves the tree unchanged */
    stele_node_t *k = mkobj(t4, "k");
    CHECK_EQ(th_write(t4, k, "a::1\n"), 0);
    log.fail_with = ENOSPC;
    CHECK_EQ(th_write(t4, k, "a::2\nb::3\n"), ENOSPC);
    CHECK_STR(th_attr(k, "a"), "1");
    CHECK(stele_node_attr(k, "b") == NULL);
    CHECK_EQ(k->version, 1);
    CHECK_EQ(stele_truncate(t4, k, NULL, NULL), ENOSPC);
    CHECK_EQ(k->nattrs, 1);
    CHECK_EQ(stele_tree_unlink(t4, "k", NULL), ENOSPC);
    CHECK(stele_tree_lookup(t4, "k") == k);
    CHECK_EQ(stele_tree_create(t4, "k2", 0, 0, 0, 0, NULL, NULL), ENOSPC);
    CHECK(stele_tree_lookup(t4, "k2") == NULL);
    /* non-persistent changes still work when the journal fails */
    CHECK_EQ(stele_tree_create(t4, "np", 0, 0, 0, STELE_CREATE_NOPERSIST, NULL, NULL), 0);
    stele_node_t *np = stele_tree_lookup(t4, "np");
    CHECK_EQ(th_write(t4, np, "a::1\n"), 0);
    log.fail_with = 0;
    stele_tree_free(t4);

    /* attribute sequence number comes from the journal */
    stele_tree_t *t5 = stele_tree_new(NULL);
    memset(&log, 0, sizeof log);
    stele_tree_set_hooks(t5, th_jhook, &log, NULL, NULL);
    stele_node_t *s = mkobj(t5, "s");
    CHECK_EQ(th_write(t5, s, "a::1\nb::2\n"), 0);
    CHECK_EQ(stele_node_attr(s, "a")->last_seq, 2);
    CHECK_EQ(th_write(t5, s, "b::3\n"), 0);
    CHECK_EQ(stele_node_attr(s, "a")->last_seq, 2);
    CHECK_EQ(stele_node_attr(s, "b")->last_seq, 3);
    stele_tree_free(t5);

    stele_tree_free(t);
    T_END();
}

static void unit_006(void)
{
    T_BEGIN("T-UNIT-006", "tree: item sets add, remove, duplicates, null items");
    stele_tree_t *t = stele_tree_new(NULL);
    stele_node_t *o = mkobj(t, "inv");

    CHECK_EQ(th_write(t, o, "[i]tools::hammer,\n"), 0);
    CHECK_STR(th_attr(o, "tools"), "hammer,");
    CHECK_EQ(th_write(t, o, "[i]tools::saw,\n"), 0);
    CHECK_STR(th_attr(o, "tools"), "hammer,saw,");
    uint64_t v = o->version;
    CHECK_EQ(th_write(t, o, "[i]tools::hammer,\n"), 0);       /* duplicate ignored */
    CHECK_STR(th_attr(o, "tools"), "hammer,saw,");
    CHECK_EQ(o->version, v + 1);                                /* still counts as a write */
    CHECK_EQ(th_write(t, o, "[-i]tools::hammer,\n"), 0);
    CHECK_STR(th_attr(o, "tools"), "saw,");
    CHECK_EQ(th_write(t, o, "[-i]tools::hammer,\n"), 0);      /* absent: no change */
    CHECK_STR(th_attr(o, "tools"), "saw,");

    /* prefix of an item is not the item */
    CHECK_EQ(th_write(t, o, "[i]tools::sa,\n"), 0);
    CHECK_STR(th_attr(o, "tools"), "saw,sa,");
    CHECK_EQ(th_write(t, o, "[-i]tools::sa,\n"), 0);
    CHECK_STR(th_attr(o, "tools"), "saw,");

    /* null items */
    CHECK_EQ(th_write(t, o, "[i]tools::,\n"), 0);
    CHECK_STR(th_attr(o, "tools"), "saw,,");
    CHECK_EQ(th_write(t, o, "[i]tools::,\n"), 0);             /* duplicate null item */
    CHECK_STR(th_attr(o, "tools"), "saw,,");
    CHECK_EQ(th_write(t, o, "[-i]tools::,\n"), 0);
    CHECK_STR(th_attr(o, "tools"), "saw,");

    /* other separators, and removing the last item leaves an empty attribute */
    CHECK_EQ(th_write(t, o, "[i]colors:c:red;\n[i]colors:c:blue;\n"), 0);
    CHECK_STR(th_attr(o, "colors"), "red;blue;");
    CHECK_STR(stele_node_attr(o, "colors")->enc, "c");
    CHECK_EQ(th_write(t, o, "[-i]colors::red;\n[-i]colors::blue;\n"), 0);
    CHECK(stele_node_attr(o, "colors") != NULL);
    CHECK_STR(th_attr(o, "colors"), "");

    /* removing from an attribute that does not exist creates nothing */
    CHECK_EQ(th_write(t, o, "[-i]ghost::x,\n"), 0);
    CHECK(stele_node_attr(o, "ghost") == NULL);

    /* one item per write: the item may not contain its own separator */
    CHECK_EQ(th_write(t, o, "[i]tools::a,b,\n"), EINVAL);
    CHECK_STR(th_attr(o, "tools"), "saw,");
    CHECK_EQ(th_write(t, o, "[i]tools::\n"), EINVAL);          /* no separator at all */

    /* a plain write replaces the whole set; later items extend the new value */
    CHECK_EQ(th_write(t, o, "tools::x,y,\n"), 0);
    CHECK_EQ(th_write(t, o, "[i]tools::z,\n"), 0);
    CHECK_STR(th_attr(o, "tools"), "x,y,z,");

    /* an unterminated stored value is normalised when the set is edited */
    CHECK_EQ(th_write(t, o, "raw::a,b\n[i]raw::c,\n"), 0);
    CHECK_STR(th_attr(o, "raw"), "a,b,c,");

    /* combination with the non-persistence qualifier */
    CHECK_EQ(th_write(t, o, "[n,i]vol::k,\n"), 0);
    CHECK(stele_node_attr(o, "vol")->qual & STELE_Q_N);
    CHECK_STR(th_attr(o, "vol"), "k,");

    /* the same arithmetic directly */
    stele_sbuf_t sb;
    int changed = -1;
    stele_sbuf_init(&sb);
    CHECK_EQ(stele_item_apply(STELE_OP_ITEM_ADD, "a,", 2, "b,", 2, &sb, &changed), 0);
    CHECK_STR(sb.p, "a,b,");
    CHECK_EQ(changed, 1);
    stele_sbuf_free(&sb);
    CHECK_EQ(stele_item_apply(STELE_OP_ITEM_ADD, "a,", 2, "a,", 2, &sb, &changed), 0);
    CHECK_STR(sb.p, "a,");
    CHECK_EQ(changed, 0);
    stele_sbuf_free(&sb);
    CHECK_EQ(stele_item_apply(STELE_OP_ITEM_DEL, "", 0, "a,", 2, &sb, &changed), 0);
    CHECK_EQ(sb.len, 0);
    CHECK_EQ(changed, 0);
    stele_sbuf_free(&sb);
    CHECK_EQ(stele_item_apply(STELE_OP_ITEM_ADD, "", 0, "", 0, &sb, &changed), EINVAL);
    stele_sbuf_free(&sb);

    /* item sets are journaled as incremental operations for persistent sets */
    th_rec_log_t log;
    memset(&log, 0, sizeof log);
    stele_tree_t *t2 = stele_tree_new(NULL);
    stele_tree_set_hooks(t2, th_jhook, &log, NULL, NULL);
    stele_node_t *j = mkobj(t2, "j");
    CHECK_EQ(th_write(t2, j, "[i]s::a,\n"), 0);   /* creates the attribute: full set */
    CHECK_EQ(th_write(t2, j, "[i]s::b,\n"), 0);   /* existing persistent: incremental */
    CHECK_EQ(th_write(t2, j, "[-i]s::a,\n"), 0);
    CHECK_STR(log.lines[1], "WRITE j [S s::a,]");
    CHECK_STR(log.lines[2], "WRITE j [A s::b,]");
    CHECK_STR(log.lines[3], "WRITE j [R s::a,]");
    stele_tree_free(t2);

    stele_tree_free(t);
    T_END();
}

int main(void)
{
    TAP_START("tree");
    unit_004();
    unit_005();
    unit_006();
    return tap_finish();
}
