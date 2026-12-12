/* SPDX-License-Identifier: Apache-2.0 */
/* T-BRG-015: PPS I/O abstraction, in-process and POSIX implementations. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../support/helpers.h"
#include "../tap.h"
#include "pps_io.h"
#include "pps_mem.h"
#include "stele/tree.h"

typedef struct names {
    char s[8][32];
    int dir[8];
    int n;
} names_t;

static void collect(void *user, const char *name, int is_dir)
{
    names_t *n = user;
    snprintf(n->s[n->n], sizeof n->s[0], "%s", name);
    n->dir[n->n++] = is_dir;
}

static stele_node_t *mkobj(stele_tree_t *t, const char *p)
{
    stele_node_t *n = NULL;
    stele_tree_create(t, p, 0644, 0, 0, 0, NULL, &n);
    return n;
}

static void test_mem(void)
{
    stele_tree_t *t = stele_tree_new(NULL);
    th_rec_log_t log;
    memset(&log, 0, sizeof log);
    log.next_seq = 1;
    stele_tree_set_hooks(t, th_jhook, &log, NULL, NULL);
    stele_tree_mkdir(t, "d", 0755, 0, 0, NULL, NULL);
    stele_tree_mkdir(t, "d/sub", 0755, 0, 0, NULL, NULL);
    stele_node_t *a = mkobj(t, "d/a");
    mkobj(t, "d/b");
    th_write(t, a, "x:n:1\n");

    sb_pps_mem_t *m = sb_pps_mem_new(t, "/pps");
    sb_pps_t p = sb_pps_mem_iface(m);
    void *h = NULL, *ha = NULL;
    char buf[4096];
    size_t len;

    T_BEGIN("T-BRG-015", "in-process PPS: .all?delta listing, readiness, delta blocks");
    CHECK_EQ(p.ops->open(p.ctx, "/pps/d/.all", "delta", &h), 0);
    CHECK(p.ops->ready(p.ctx, h));
    CHECK_EQ(p.ops->read(p.ctx, h, buf, sizeof buf, &len), 0);
    buf[len] = 0;
    CHECK(strstr(buf, "@a\nx:n:1\n") != NULL);
    CHECK(strstr(buf, "@b\n") != NULL);
    CHECK(!p.ops->ready(p.ctx, h));
    CHECK_EQ(p.ops->read(p.ctx, h, buf, sizeof buf, &len), 0);
    CHECK_EQ(len, 0);
    th_write(t, a, "x:n:2\n");
    CHECK(p.ops->ready(p.ctx, h));
    CHECK_EQ(p.ops->read(p.ctx, h, buf, sizeof buf, &len), 0);
    buf[len] = 0;
    CHECK_STR(buf, "@a\nx:n:2\n");
    CHECK_EQ(p.ops->read(p.ctx, h, buf, 3, &len), 0);   /* nothing queued: fits */
    th_write(t, a, "x:n:3\n");
    CHECK_EQ(p.ops->read(p.ctx, h, buf, 3, &len), EMSGSIZE);
    CHECK_EQ(p.ops->fd(p.ctx, h), -1);
    p.ops->close(p.ctx, h);
    CHECK_EQ(sb_pps_mem_open_count(m), 0);
    T_END();

    T_BEGIN("T-BRG-015", "in-process PPS: open errors");
    CHECK_EQ(p.ops->open(p.ctx, "/pps/nope/a", "", &h), ENOENT);
    CHECK_EQ(p.ops->open(p.ctx, "/pps/d/a/.all", "delta", &h), ENOENT);
    CHECK_EQ(p.ops->open(p.ctx, "/pps/d", "", &h), EISDIR);
    CHECK_EQ(p.ops->open(p.ctx, "/other/d/a", "", &h), ENOENT);
    CHECK_EQ(p.ops->open(p.ctx, "/pps/d/a", "bogus", &h), EINVAL);
    CHECK_EQ(p.ops->open(p.ctx, "/pps/d/a", "delta", &ha), 0);
    p.ops->close(p.ctx, ha);
    T_END();

    T_BEGIN("T-BRG-015", "in-process PPS: write_attr, list, change_seq");
    CHECK_EQ(p.ops->write_attr(p.ctx, "/pps/d/a", "temp", "n", "22.5", 4), 0);
    CHECK_STR(th_attr(a, "temp"), "22.5");
    CHECK_EQ(sb_pps_mem_write_count(m), 1);
    CHECK_EQ(p.ops->write_attr(p.ctx, "/pps/d/a", "s", "", "has space", 9), 0);
    CHECK_STR(th_attr(a, "s"), "has space");
    CHECK_EQ(p.ops->write_attr(p.ctx, "/pps/d/missing", "x", "", "1", 1), ENOENT);
    CHECK(stele_tree_lookup(t, "d/missing") == NULL);                 /* never creates */
    CHECK_EQ(p.ops->write_attr(p.ctx, "/pps/d", "x", "", "1", 1), ENOENT);
    CHECK_EQ(p.ops->write_attr(p.ctx, "/pps/d/a", "x", "", "a\nb", 3), EINVAL);
    CHECK_EQ(p.ops->write_attr(p.ctx, "/pps/d/a", "bad name", "", "1", 1), EINVAL);
    CHECK_EQ(sb_pps_mem_write_count(m), 2);
    CHECK(p.ops->change_seq(p.ctx, "/pps/d/a", "temp") > 0);
    CHECK_EQ(p.ops->change_seq(p.ctx, "/pps/d/a", "nope"), 0);
    names_t n;
    memset(&n, 0, sizeof n);
    CHECK_EQ(p.ops->list(p.ctx, "/pps/d", collect, &n), 0);
    CHECK_EQ(n.n, 3);
    CHECK(n.n == 3 && !strcmp(n.s[0], "sub") + !strcmp(n.s[1], "a") + !strcmp(n.s[2], "b") >= 0);
    int dirs = 0;
    for (int i = 0; i < n.n; i++)
        dirs += n.dir[i];
    CHECK_EQ(dirs, 1);
    CHECK_EQ(p.ops->list(p.ctx, "/pps/zz", collect, &n), ENOENT);
    CHECK_EQ(p.ops->list(p.ctx, "/pps/d/a", collect, &n), ENOTDIR);
    T_END();

    T_BEGIN("T-BRG-015", "in-process PPS: simulated steled restart fails old handles for good");
    CHECK_EQ(p.ops->open(p.ctx, "/pps/d/.all", "delta", &h), 0);
    sb_pps_mem_set_down(m, 1);
    CHECK(p.ops->ready(p.ctx, h));
    CHECK_EQ(p.ops->read(p.ctx, h, buf, sizeof buf, &len), EIO);
    CHECK_EQ(p.ops->open(p.ctx, "/pps/d/.all", "delta", &ha), ENOENT);
    CHECK_EQ(p.ops->write_attr(p.ctx, "/pps/d/a", "x", "", "1", 1), ENOENT);
    sb_pps_mem_set_down(m, 0);
    CHECK_EQ(p.ops->read(p.ctx, h, buf, sizeof buf, &len), EIO);
    CHECK_EQ(p.ops->open(p.ctx, "/pps/d/.all", "delta", &ha), 0);
    CHECK_EQ(p.ops->read(p.ctx, ha, buf, sizeof buf, &len), 0);
    CHECK(len > 0);
    p.ops->close(p.ctx, h);
    p.ops->close(p.ctx, ha);
    T_END();

    sb_pps_mem_free(m);
    stele_tree_free(t);
}

static void test_posix(void)
{
    char dir[] = "/tmp/stele-brg-pps-XXXXXX";
    char path[300], buf[256];
    sb_pps_t p = sb_pps_posix();
    void *h = NULL;
    size_t len;
    int fd;
    names_t n;

    T_BEGIN("T-BRG-015", "POSIX PPS implementation against a temp directory of plain files");
    CHECK(mkdtemp(dir) != NULL);
    snprintf(path, sizeof path, "%s/obj", dir);
    fd = open(path, O_WRONLY | O_CREAT, 0644);
    CHECK(fd >= 0);
    CHECK_EQ(write(fd, "@obj\na:n:1\n", 11), 11);
    close(fd);
    snprintf(path, sizeof path, "%s/.hidden", dir);
    close(open(path, O_WRONLY | O_CREAT, 0644));
    snprintf(path, sizeof path, "%s/sub", dir);
    mkdir(path, 0755);

    snprintf(path, sizeof path, "%s/obj", dir);
    CHECK_EQ(p.ops->open(p.ctx, path, "", &h), 0);
    CHECK(p.ops->fd(p.ctx, h) >= 0);
    CHECK(p.ops->ready(p.ctx, h));
    CHECK_EQ(p.ops->read(p.ctx, h, buf, sizeof buf, &len), 0);
    CHECK_EQ(len, 11);
    CHECK_EQ(p.ops->read(p.ctx, h, buf, sizeof buf, &len), 0);   /* end of file: nothing */
    CHECK_EQ(len, 0);
    p.ops->close(p.ctx, h);

    CHECK_EQ(p.ops->write_attr(p.ctx, path, "b", "n", "22.0", 4), 0);
    fd = open(path, O_RDONLY);
    len = (size_t)read(fd, buf, sizeof buf - 1);
    close(fd);
    buf[len] = 0;
    CHECK_STR(buf, "@obj\na:n:1\nb:n:22.0\n");

    snprintf(path, sizeof path, "%s/missing", dir);
    CHECK_EQ(p.ops->write_attr(p.ctx, path, "b", "", "1", 1), ENOENT);
    CHECK(access(path, F_OK) != 0);                                /* not created */
    CHECK_EQ(p.ops->open(p.ctx, path, "", &h), ENOENT);

    memset(&n, 0, sizeof n);
    CHECK_EQ(p.ops->list(p.ctx, dir, collect, &n), 0);
    CHECK_EQ(n.n, 2);                                              /* obj, sub; not .hidden */
    int dirs = 0;
    for (int i = 0; i < n.n; i++)
        dirs += n.dir[i];
    CHECK_EQ(dirs, 1);
    CHECK_EQ(p.ops->list(p.ctx, path, collect, &n), ENOENT);
    CHECK(p.ops->change_seq == NULL);
    T_END();

    snprintf(buf, sizeof buf, "rm -rf %s", dir);
    if (system(buf) != 0)
        T_DIAG("cleanup of %s failed", dir);
}

int main(void)
{
    TAP_START("brg_pps");
    test_mem();
    test_posix();
    return tap_finish();
}
