/* SPDX-License-Identifier: Apache-2.0 */
/* Writes the seed corpus of fuzz_journal (tests/fuzz/corpus/journal/) from a
 * real recovery run on the in-memory file system: valid journals, snapshots
 * and journal tails in the input format described in fuzz_journal.c.
 *
 *   make fuzz-seeds     (or: mkseeds <output directory>)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../support/pt.h"

static void must(int cond, const char *what)
{
    if (!cond) {
        fprintf(stderr, "mkseeds: %s failed\n", what);
        exit(1);
    }
}

static void wr(stele_tree_t *t, const char *path, const char *text)
{
    stele_node_t *n = stele_tree_lookup(t, path);
    stele_wbatch_t b;

    must(n != NULL, "lookup");
    stele_wbatch_init(&b);
    must(stele_parse_write(text, strlen(text), NULL, &b) == 0, "parse");
    must(stele_apply(t, n, &b, NULL, NULL) == 0, "apply");
    stele_wbatch_free(&b);
}

static void workload(stele_tree_t *t)
{
    must(stele_tree_mkdir(t, "demo", 0755, 0, 0, NULL, NULL) == 0, "mkdir");
    must(stele_tree_mkdir(t, "demo/hvac", 0755, 100, 200, NULL, NULL) == 0, "mkdir");
    must(stele_tree_create(t, "demo/hvac/status", 0644, 0, 0, 0, NULL, NULL) == 0, "create");
    must(stele_tree_create(t, "demo/hvac/control", 0666, 0, 0, 0, NULL, NULL) == 0, "create");
    must(stele_tree_create(t, "demo/cache", 0644, 0, 0, STELE_CREATE_NOPERSIST, NULL, NULL) == 0, "create");
    wr(t, "demo/hvac/status", "temp_c:n:21.5\nmode::auto\nok:b:true\n");
    wr(t, "demo/hvac/status", "temp_c:n:22.0\n-mode\n[n]scratch::x\n");
    wr(t, "demo/hvac/control", "setpoint:n:21\n[i]modes::heat,\n[i]modes::cool,\n");
    wr(t, "demo/hvac/control", "[-i]modes::heat,\n");
    wr(t, "demo/cache", "k::v\n");
    must(stele_tree_create(t, "demo/old", 0644, 0, 0, 0, NULL, NULL) == 0, "create");
    wr(t, "demo/old", "x:json:{\"a\":1}\n");
    must(stele_tree_unlink(t, "demo/old", NULL) == 0, "unlink");
    must(stele_tree_create(t, "demo/tmp", 0644, 0, 0, 0, NULL, NULL) == 0, "create");
    wr(t, "demo/tmp", "z:n:1\n");
    must(stele_truncate(t, stele_tree_lookup(t, "demo/tmp"), NULL, NULL) == 0, "truncate");
    must(stele_tree_set_nopersist(t, stele_tree_lookup(t, "demo/hvac/status"), 1, NULL, NULL) == 0, "nopersist");
    must(stele_tree_mkdir(t, "demo/gone", 0755, 0, 0, NULL, NULL) == 0, "mkdir");
    must(stele_tree_rmdir(t, "demo/gone", NULL) == 0, "rmdir");
}

static void save(const char *dir, const char *name, unsigned mode, const uint8_t *pre, size_t prelen,
                 const uint8_t *p, size_t n)
{
    char path[512];
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "wb");
    must(f != NULL, "fopen");
    fputc((int)mode, f);
    if (prelen)
        fwrite(pre, 1, prelen, f);
    if (n)
        fwrite(p, 1, n, f);
    must(fclose(f) == 0, "fclose");
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "tests/fuzz/corpus/journal";
    evlog_t ev = {0};
    stele_tree_t *t = NULL;
    stele_recovery_t info;
    ffs_t *f = ffs_new();
    uint8_t *jr = NULL, *snap = NULL, *tail = NULL;
    size_t jn = 0, sn = 0, tn = 0;
    uint8_t len[2];
    char cmd[600];

    snprintf(cmd, sizeof cmd, "mkdir -p '%s'", dir);
    must(system(cmd) == 0, "mkdir output");

    /* a killed process: the journal holds every record, no snapshot yet */
    ffs_mkdirs(f, PT_DIR);
    must(pt_open(f, STELE_SYNC_ALWAYS, 0, &ev, &t, &info) == 0, "open");
    workload(t);
    stele_tree_abandon(t);
    must(ffs_get(f, PT_DIR "/journal", &jr, &jn) == 0, "journal");
    save(dir, "journal-valid", 0, NULL, 0, jr, jn);
    save(dir, "journal-valid-repair", 8, NULL, 0, jr, jn);
    save(dir, "journal-torn-tail", 4, NULL, 0, jr, jn - 11);
    save(dir, "journal-records-only", 2 | 8 | 16, NULL, 0, jr + STELE_JHDR_SIZE, jn - STELE_JHDR_SIZE);
    save(dir, "journal-records-twice", 2 | 4 | 8 | 16 | 64, NULL, 0, jr + STELE_JHDR_SIZE, jn - STELE_JHDR_SIZE);
    ffs_free(f);

    /* an orderly stop: snapshot and an empty journal */
    f = ffs_new();
    ffs_mkdirs(f, PT_DIR);
    must(pt_open(f, STELE_SYNC_ALWAYS, 0, &ev, &t, &info) == 0, "open");
    workload(t);
    must(stele_tree_close(t) == 0, "close");
    must(ffs_get(f, PT_DIR "/snapshot", &snap, &sn) == 0, "snapshot");
    save(dir, "snapshot-valid", 1, NULL, 0, snap, sn);
    save(dir, "snapshot-valid-rebuilt", 1 | 8 | 16 | 32, NULL, 0, snap, sn);

    /* more work after the snapshot, then a kill: a journal that belongs to it */
    must(pt_open(f, STELE_SYNC_ALWAYS, 0, &ev, &t, &info) == 0, "reopen");
    wr(t, "demo/hvac/control", "setpoint:n:23\nfan:n:2\n");
    must(stele_tree_create(t, "demo/late", 0644, 0, 0, 0, NULL, NULL) == 0, "create");
    wr(t, "demo/late", "a::b\n");
    stele_tree_abandon(t);
    must(ffs_get(f, PT_DIR "/journal", &tail, &tn) == 0 && tn > STELE_JHDR_SIZE, "tail");
    stele_put_u16(len, (uint16_t)sn);
    {
        uint8_t *both = malloc(sn + tn);
        must(both != NULL, "malloc");
        memcpy(both, snap, sn);
        memcpy(both + sn, tail + STELE_JHDR_SIZE, tn - STELE_JHDR_SIZE);
        save(dir, "snapshot-and-journal", 3 | 8 | 16, len, 2, both, sn + tn - STELE_JHDR_SIZE);
        free(both);
    }
    save(dir, "records-after-snapshot", 2 | 8 | 16, NULL, 0, tail + STELE_JHDR_SIZE, tn - STELE_JHDR_SIZE);
    free(jr);
    free(snap);
    free(tail);
    ffs_free(f);
    return 0;
}
