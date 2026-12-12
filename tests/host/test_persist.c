/* SPDX-License-Identifier: Apache-2.0 */
/* T-PER host persistence tests (TESTING.md section 5). Most run on the
 * in-memory fault-injecting file system; T-PER-001 also runs on real files. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../support/helpers.h"
#include "../support/pt.h"
#include "../tap.h"

#define SEED 20261207ull

static jlog_t JL;   /* large, keep off the stack */

static int open_fresh(ffs_t **f, evlog_t *ev, stele_tree_t **t, int sync)
{
    *f = ffs_new();
    memset(ev, 0, sizeof *ev);
    return pt_open(*f, sync, 0, ev, t, NULL);
}

static int count_prefix(ffs_t *f, const char *prefix)
{
    return ffs_count(f, prefix);
}

/* ---------------------------------------------------------------------------- */

static void rm_all(const char *dir)
{
    static const char *const names[] = {"LOCK", "meta", "meta.tmp", "snapshot", "snapshot.tmp",
                                        "journal", "journal.tmp"};
    char p[600];
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        snprintf(p, sizeof p, "%s/%s", dir, names[i]);
        unlink(p);
    }
    snprintf(p, sizeof p, "%s/quarantine", dir);
    rmdir(p);
    rmdir(dir);
}

static void per_001(void)
{
    T_BEGIN("T-PER-001", "objects, directories and attributes survive an orderly restart (real files and fake)");
    /* real files in a temporary directory */
    char dir[] = "/tmp/stele-per-001-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    stele_persist_opts_t o;
    memset(&o, 0, sizeof o);
    o.dir = dir;
    o.sync = STELE_SYNC_GROUP;
    stele_tree_t *t = NULL;
    stele_recovery_t info;
    CHECK_EQ(stele_tree_open(&o, &t, &info), 0);
    CHECK_EQ(info.boot, 1);
    CHECK_EQ(info.clean, 1);   /* nothing existed before */
    wl_t *w = wl_new(SEED);
    pt_steps(w, t, NULL, 300, NULL);
    char *live = tree_dump(t);
    CHECK_EQ(stele_tree_close(t), 0);

    stele_tree_t *t2 = NULL;
    CHECK_EQ(stele_tree_open(&o, &t2, &info), 0);
    CHECK_EQ(info.boot, 2);
    CHECK_EQ(info.clean, 1);
    CHECK_EQ(info.replayed, 0);          /* everything came from the snapshot */
    CHECK_EQ(info.result, STELE_RC_OK);
    char *dump = tree_dump(t2);
    CHECK_STR(dump, wl_proj(w, wl_acked(w)));
    CHECK(strncmp(dump, "!NON", 4) != 0);
    CHECK(strlen(live) >= strlen(dump));   /* the live tree also holds non-persistent data */
    free(live);
    free(dump);
    /* second restart without any change in between */
    CHECK_EQ(stele_tree_close(t2), 0);
    stele_tree_t *t3 = NULL;
    CHECK_EQ(stele_tree_open(&o, &t3, &info), 0);
    dump = tree_dump(t3);
    CHECK_STR(dump, wl_proj(w, wl_acked(w)));
    free(dump);
    stele_tree_abandon(t3);
    wl_free(w);
    rm_all(dir);

    /* fake file system: same property, and a second open of a locked directory is refused */
    ffs_t *f;
    evlog_t ev;
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_GROUP), 0);
    w = wl_new(SEED + 1);
    pt_steps(w, t, f, 200, NULL);
    stele_tree_t *other = NULL;
    evlog_t ev2;
    memset(&ev2, 0, sizeof ev2);
    CHECK_EQ(pt_open(f, STELE_SYNC_GROUP, 0, &ev2, &other, NULL), EBUSY);
    CHECK(other == NULL);
    CHECK_EQ(stele_tree_close(t), 0);
    CHECK_EQ(pt_open(f, STELE_SYNC_GROUP, 0, &ev2, &other, &info), 0);
    dump = tree_dump(other);
    CHECK_STR(dump, wl_proj(w, wl_acked(w)));
    free(dump);
    stele_tree_abandon(other);
    wl_free(w);
    ffs_free(f);
    T_END();
}

static void per_002(void)
{
    T_BEGIN("T-PER-002", "every persistent write is in the journal before the reply; worked example record");
    ffs_t *f;
    evlog_t ev;
    stele_tree_t *t;
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_GROUP), 0);
    wl_t *w = wl_new(SEED + 2);
    int mismatches = 0, checked = 0;
    for (int i = 0; i < 120; i++) {
        if (pt_steps(w, t, f, 1, NULL))
            mismatches++;
        /* the writer has its reply: kill the process now and recover */
        stele_recovery_t info;
        int err;
        char *d = pt_recover_dump(f, FFS_KILL, 0, STELE_SYNC_GROUP, 0, &info, &err);
        checked++;
        if (!d || strcmp(d, wl_proj(w, wl_acked(w))) != 0)
            mismatches++;
        free(d);
    }
    CHECK_EQ(checked, 120);
    CHECK_EQ(mismatches, 0);
    stele_tree_abandon(t);
    wl_free(w);
    ffs_free(f);

    /* worked example: change 1204 at 2026-12-07 08:00:00.123456789 UTC */
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_GROUP), 0);
    CHECK_EQ(stele_tree_mkdir(t, "demo", 0755, 0, 0, NULL, NULL), 0);
    CHECK_EQ(stele_tree_mkdir(t, "demo/hvac", 0755, 0, 0, NULL, NULL), 0);
    stele_node_t *o = NULL;
    CHECK_EQ(stele_tree_create(t, "demo/hvac/status", 0644, 0, 0, 0, NULL, &o), 0);
    for (int i = 4; i <= 1203; i++) {
        char text[64];
        snprintf(text, sizeof text, "n:n:%d\n", i);
        CHECK_EQ(th_write(t, o, text), 0);
    }
    CHECK_EQ(t->last_seq, 1203);
    ev.clock = 1796630400123456789ull - 1000;   /* the clock adds 1000 per reading */
    long before = ffs_size(f, PT_DIR "/journal");
    CHECK_EQ(th_write(t, o, "temp_c:n:22.0\n"), 0);
    long after = ffs_size(f, PT_DIR "/journal");
    CHECK_EQ(after - before, 71);
    uint8_t *data;
    size_t len;
    CHECK_EQ(ffs_get(f, PT_DIR "/journal", &data, &len), 0);
    CHECK_EQ(len, (size_t)after);
    CHECK(len >= 71 && memcmp(data + len - 71, pt_worked_example, 71) == 0);
    free(data);
    stele_tree_abandon(t);
    ffs_free(f);
    T_END();
}

static void per_003(void)
{
    T_BEGIN("T-PER-003", "-S always: every acknowledged write is durable (fault hook drops unsynced data)");
    ffs_t *f;
    evlog_t ev;
    stele_tree_t *t;
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_ALWAYS), 0);
    wl_t *w = wl_new(SEED + 3);
    int bad = 0;
    for (int i = 0; i < 150; i++) {
        pt_steps(w, t, f, 1, NULL);
        stele_recovery_t info;
        int err;
        char *d = pt_recover_dump(f, FFS_POWER, 0, STELE_SYNC_ALWAYS, 0, &info, &err);
        if (!d || strcmp(d, wl_proj(w, wl_acked(w))) != 0)
            bad++;
        free(d);
    }
    CHECK_EQ(bad, 0);
    CHECK(ev.j > 0);   /* j events were emitted for the syncs */
    stele_jinfo_t ji;
    stele_journal_info(t, &ji);
    CHECK_EQ(ji.durable_seq, t->last_seq);
    stele_tree_abandon(t);
    wl_free(w);
    ffs_free(f);
    T_END();
}

static void per_004(void)
{
    T_BEGIN("T-PER-004", "-S group:50: loss limited to writes after the last completed group fsync");
    ffs_t *f;
    evlog_t ev;
    stele_tree_t *t;
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_GROUP), 0);
    wl_t *w = wl_new(SEED + 4);
    pt_steps(w, t, f, 40, NULL);
    stele_jinfo_t ji;
    stele_journal_info(t, &ji);
    CHECK(ji.durable_seq < t->last_seq);     /* acknowledged but not durable */
    CHECK_EQ(stele_journal_tick(t, 1000000000ull), 0);   /* 1 s: first sync */
    int synced = wl_acked(w);
    stele_journal_info(t, &ji);
    CHECK_EQ(ji.durable_seq, t->last_seq);
    pt_steps(w, t, f, 30, NULL);
    long calls_before = 0;
    ffs_reset_calls(f);
    CHECK_EQ(stele_journal_tick(t, 1000000000ull + 10000000ull), 0);   /* 10 ms later: too early */
    calls_before = ffs_calls(f);
    CHECK_EQ(calls_before, 0);
    int acked = wl_acked(w);

    /* power cut now: exactly the state of the last fsync */
    stele_recovery_t info;
    int err;
    char *d = pt_recover_dump(f, FFS_POWER, 0, STELE_SYNC_GROUP, 0, &info, &err);
    CHECK(d != NULL);
    CHECK_STR(d, wl_proj(w, synced));
    free(d);
    /* with torn tails: some prefix, never older than the last fsync, never newer than acknowledged */
    int ok = 1;
    for (uint64_t seed = 1; seed <= 40; seed++) {
        d = pt_recover_dump(f, FFS_POWER_TORN, seed, STELE_SYNC_GROUP, 0, &info, &err);
        if (!d || pt_find_proj(w, d, synced, acked) < 0)
            ok = 0;
        free(d);
    }
    CHECK(ok);
    /* a kill loses nothing */
    d = pt_recover_dump(f, FFS_KILL, 0, STELE_SYNC_GROUP, 0, &info, &err);
    CHECK_STR(d, wl_proj(w, acked));
    free(d);

    /* after the group interval the tick makes it durable */
    CHECK_EQ(stele_journal_tick(t, 1000000000ull + 60000000ull), 0);
    d = pt_recover_dump(f, FFS_POWER, 0, STELE_SYNC_GROUP, 0, &info, &err);
    CHECK_STR(d, wl_proj(w, acked));
    free(d);
    stele_tree_abandon(t);
    wl_free(w);
    ffs_free(f);
    T_END();
}

static void per_005(void)
{
    T_BEGIN("T-PER-005", "fsync() makes the latest change durable in group mode");
    ffs_t *f;
    evlog_t ev;
    stele_tree_t *t;
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_GROUP), 0);
    wl_t *w = wl_new(SEED + 5);
    pt_steps(w, t, f, 25, NULL);
    stele_recovery_t info;
    int err;
    char *d = pt_recover_dump(f, FFS_POWER, 0, STELE_SYNC_GROUP, 0, &info, &err);
    CHECK(d && strcmp(d, wl_proj(w, wl_acked(w))) != 0);   /* not durable yet */
    free(d);
    CHECK_EQ(stele_journal_sync(t), 0);
    d = pt_recover_dump(f, FFS_POWER, 0, STELE_SYNC_GROUP, 0, &info, &err);
    CHECK_STR(d, wl_proj(w, wl_acked(w)));
    free(d);
    stele_tree_abandon(t);
    wl_free(w);
    ffs_free(f);
    T_END();
}

static ffs_t *build_journal(int steps, wl_t **wout, int sync)
{
    ffs_t *f;
    evlog_t ev;
    stele_tree_t *t;
    open_fresh(&f, &ev, &t, sync);
    wl_t *w = wl_new(SEED + 6);
    memset(&JL, 0, sizeof JL);
    pt_steps(w, t, f, steps, &JL);
    stele_journal_sync(t);
    ffs_t *c = ffs_clone(f, FFS_KILL, 0);
    stele_tree_abandon(t);
    ffs_free(f);
    *wout = w;
    return c;
}

static void put_journal(ffs_t *f, const uint8_t *d, size_t n)
{
    ffs_put(f, PT_DIR "/journal", d, n);
}

static void per_006_to_010(void)
{
    wl_t *w;
    ffs_t *base = build_journal(60, &w, STELE_SYNC_GROUP);
    uint8_t *jd;
    size_t jn;
    CHECK_EQ(ffs_get(base, PT_DIR "/journal", &jd, &jn), 0);
    int nrec = JL.n;
    stele_recovery_t info;
    evlog_t ev;
    stele_tree_t *t;
    ffs_t *f;
    char *d;
    char qn[160];

    /* T-PER-006: torn final record */
    T_BEGIN("T-PER-006", "a torn final record is truncated, quarantined and reported in rc");
    f = ffs_clone(base, FFS_KILL, 0);
    long last_start = nrec > 1 ? JL.end[nrec - 1] : 40;
    put_journal(f, jd, (size_t)JL.end[nrec] - 10);
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(f, STELE_SYNC_GROUP, 0, &ev, &t, &info), 0);
    CHECK_EQ(info.replayed, nrec - 1);
    CHECK_EQ(info.result, STELE_RC_TRUNCATED);
    CHECK_EQ(info.torn, JL.end[nrec] - 10 - last_start);
    CHECK_EQ(ev.rc, 1);
    CHECK_EQ(ev.last_rc.result, STELE_RC_TRUNCATED);
    CHECK_EQ(ev.last_rc.replayed, nrec - 1);
    CHECK(strlen(ev.last_rc.quarantine) > 0);
    d = tree_dump(t);
    CHECK_STR(d, wl_proj(w, JL.proj[nrec - 1]));
    free(d);
    stele_tree_abandon(t);
    ffs_free(f);
    T_END();

    /* T-PER-007: CRC mismatch in the middle stops replay at that record */
    T_BEGIN("T-PER-007", "a CRC mismatch in the middle stops replay at that record");
    f = ffs_clone(base, FFS_KILL, 0);
    int victim = 20;                                  /* record 20, 1-based */
    long vstart = JL.end[victim - 1];
    ffs_flip_bit(f, PT_DIR "/journal", (size_t)vstart + 30, 3);
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(f, STELE_SYNC_GROUP, 0, &ev, &t, &info), 0);
    CHECK_EQ(info.replayed, victim - 1);
    CHECK_EQ(info.result, STELE_RC_TRUNCATED);
    CHECK_EQ(info.torn, (long)jn - vstart);
    d = tree_dump(t);
    CHECK_STR(d, wl_proj(w, JL.proj[victim - 1]));      /* later, intact records are not used */
    free(d);
    stele_tree_abandon(t);
    ffs_free(f);
    T_END();

    /* T-PER-008: the quarantine file holds exactly the discarded bytes */
    T_BEGIN("T-PER-008", "the quarantine file holds exactly the discarded bytes");
    f = ffs_clone(base, FFS_KILL, 0);
    ffs_flip_bit(f, PT_DIR "/journal", (size_t)vstart + 30, 3);
    uint8_t *damaged;
    size_t dn;
    CHECK_EQ(ffs_get(f, PT_DIR "/journal", &damaged, &dn), 0);
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(f, STELE_SYNC_GROUP, 0, &ev, &t, &info), 0);
    snprintf(qn, sizeof qn, PT_DIR "/quarantine/journal.0.%ld.%llu", vstart,
             (unsigned long long)info.boot);
    uint8_t *q;
    size_t qlen;
    CHECK_EQ(ffs_get(f, qn, &q, &qlen), 0);
    CHECK_EQ(qlen, dn - (size_t)vstart);
    CHECK(qlen == dn - (size_t)vstart && memcmp(q, damaged + vstart, qlen) == 0);
    CHECK_STR(info.quarantine, qn + strlen(PT_DIR "/quarantine/"));
    CHECK_EQ(count_prefix(f, PT_DIR "/quarantine/"), 1);
    free(q);
    free(damaged);
    stele_tree_abandon(t);
    ffs_free(f);
    T_END();

    /* T-PER-009: a sequence gap is corruption */
    T_BEGIN("T-PER-009", "a sequence gap is treated as corruption");
    f = ffs_clone(base, FFS_KILL, 0);
    {
        int cut = 10;   /* remove record 10 completely */
        size_t s0 = (size_t)JL.end[cut - 1], s1 = (size_t)JL.end[cut];
        uint8_t *g = malloc(jn);
        memcpy(g, jd, s0);
        memcpy(g + s0, jd + s1, jn - s1);
        put_journal(f, g, jn - (s1 - s0));
        free(g);
        memset(&ev, 0, sizeof ev);
        CHECK_EQ(pt_open(f, STELE_SYNC_GROUP, 0, &ev, &t, &info), 0);
        CHECK_EQ(info.replayed, cut - 1);
        CHECK_EQ(info.result, STELE_RC_TRUNCATED);
        d = tree_dump(t);
        CHECK_STR(d, wl_proj(w, JL.proj[cut - 1]));
        free(d);
        stele_tree_abandon(t);
    }
    ffs_free(f);
    T_END();

    /* T-PER-010: wild payload_len never causes a big allocation */
    T_BEGIN("T-PER-010", "a wild payload_len never causes a large allocation");
    static const uint32_t wild[] = {0xFFFFFFF0u, 0x80000000u, 131041u, 131040u, 0x7FFFFFFFu};
    for (size_t i = 0; i < sizeof wild / sizeof *wild; i++) {
        f = ffs_clone(base, FFS_KILL, 0);
        uint8_t *m = malloc(jn);
        memcpy(m, jd, jn);
        stele_put_u32(m + JL.end[4] + 8, wild[i]);   /* record 5 */
        put_journal(f, m, jn);
        free(m);
        memset(&ev, 0, sizeof ev);
        stele_alloc_max_reset();
        CHECK_EQ(pt_open(f, STELE_SYNC_GROUP, 0, &ev, &t, &info), 0);
        size_t big = stele_alloc_max();
        if (big > 131072)
            T_DIAG("wild length 0x%x: largest allocation %zu", wild[i], big);
        CHECK(big <= 131072);
        CHECK_EQ(info.replayed, 5 - 1 + 0);
        CHECK_EQ(info.result, STELE_RC_TRUNCATED);
        d = tree_dump(t);
        CHECK_STR(d, wl_proj(w, JL.proj[4]));
        free(d);
        stele_tree_abandon(t);
        ffs_free(f);
    }
    T_END();
    free(jd);
    ffs_free(base);
    wl_free(w);
}

static void per_011(void)
{
    T_BEGIN("T-PER-011", "compaction starts at 4 MiB or 65 536 records");
    ffs_t *f;
    evlog_t ev;
    stele_tree_t *t;
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_GROUP), 0);
    stele_node_t *o = NULL;
    CHECK_EQ(stele_tree_create(t, "c", 0600, 0, 0, 0, NULL, &o), 0);   /* record 1 */
    stele_jinfo_t ji;
    uint64_t now = 1000000000ull;
    for (int i = 2; i <= 65535; i++) {
        char text[32];
        snprintf(text, sizeof text, "n:n:%d\n", i);
        if (th_write(t, o, text) != 0) {
            CHECK(0);
            break;
        }
    }
    stele_journal_info(t, &ji);
    CHECK_EQ(ji.records, 65535);
    CHECK(ji.size < 4u * 1024 * 1024);
    CHECK_EQ(stele_journal_tick(t, now), 0);
    stele_journal_info(t, &ji);
    CHECK_EQ(ji.compactions, 0);                 /* 65 535 records: not yet */
    CHECK_EQ(ji.snap_gen, 0);
    CHECK_EQ(th_write(t, o, "n:n:65536\n"), 0);
    stele_journal_info(t, &ji);
    CHECK_EQ(ji.records, 65536);
    CHECK_EQ(stele_journal_tick(t, now + 1), 0);
    stele_journal_info(t, &ji);
    CHECK_EQ(ji.compactions, 1);                 /* 65 536 records: compact */
    CHECK_EQ(ji.snap_gen, 1);
    CHECK_EQ(ji.records, 0);
    CHECK_EQ(ji.size, 40);
    CHECK_EQ(ev.cp, 1);
    CHECK_EQ(ev.last_cp.gen, 1);
    stele_tree_abandon(t);
    ffs_free(f);

    /* by size: 16 KiB writes until the journal reaches 4 MiB */
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_GROUP), 0);
    CHECK_EQ(stele_tree_create(t, "b", 0600, 0, 0, 0, NULL, &o), 0);
    char *text = malloc(20000);
    memcpy(text, "v::", 3);
    memset(text + 3, 'x', 16384);
    text[3 + 16384] = '\n';
    text[3 + 16385] = 0;
    int early = 0, compacted_at = -1;
    for (int i = 0; i < 400 && compacted_at < 0; i++) {
        text[3] = (char)('a' + i % 26);
        CHECK_EQ(th_write(t, o, text), 0);
        stele_journal_info(t, &ji);
        uint64_t size_before = ji.size;
        CHECK_EQ(stele_journal_tick(t, now + 1000 + (uint64_t)i), 0);
        stele_journal_info(t, &ji);
        if (ji.compactions == 0 && size_before >= 4u * 1024 * 1024)
            early++;
        if (ji.compactions == 1) {
            compacted_at = i;
            CHECK(size_before >= 4u * 1024 * 1024);          /* not earlier ... */
            CHECK(size_before - 16400 < 4u * 1024 * 1024);   /* ... and not later than the first crossing */
        }
    }
    CHECK(compacted_at > 0);
    CHECK_EQ(early, 0);
    free(text);
    stele_tree_abandon(t);
    ffs_free(f);
    T_END();
}

static int tmp_files(ffs_t *f)
{
    return ffs_exists(f, PT_DIR "/journal.tmp") ? 1 : 0;
}

static int read_snap_gen(ffs_t *f, uint64_t *gen)
{
    uint8_t *d;
    size_t n;
    uint64_t last;
    uint32_t no, nd;
    if (ffs_get(f, PT_DIR "/snapshot", &d, &n) != 0)
        return -1;
    int rc = n >= 48 ? stele_shdr_decode(d, gen, &last, &no, &nd) : -1;
    free(d);
    return rc;
}

static void per_012(void)
{
    T_BEGIN("T-PER-012", "generations increase by one; never more than one journal.tmp");
    ffs_t *f;
    evlog_t ev;
    stele_tree_t *t;
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_ALWAYS), 0);
    wl_t *w = wl_new(SEED + 12);
    uint64_t prev = 0, gen = 0;
    int ok_gen = 1, ok_tmp = 1;
    for (int round = 1; round <= 6; round++) {
        pt_steps(w, t, f, 15, NULL);
        CHECK_EQ(stele_compact_begin(t), 0);
        uint64_t seq_at_begin = t->last_seq;
        ok_tmp &= tmp_files(f) == 1;
        CHECK_EQ(stele_compact_begin(t), EBUSY);     /* no second switch while one is in progress */
        pt_steps(w, t, f, 5, NULL);                 /* writers continue into journal.tmp */
        ok_tmp &= tmp_files(f) == 1;
        stele_jinfo_t ji;
        stele_journal_info(t, &ji);
        CHECK(ji.has_tmp && ji.compacting);
        CHECK_EQ(stele_compact_finish(t), 0);
        ok_tmp &= tmp_files(f) == 0;
        CHECK(read_snap_gen(f, &gen) == 0);
        ok_gen &= gen == prev + 1;
        prev = gen;
        stele_journal_info(t, &ji);
        CHECK_EQ(ji.gen, gen);
        CHECK_EQ(ji.snap_gen, gen);
        CHECK_EQ(ji.records, t->last_seq - seq_at_begin);   /* only what was written during the compaction */
    }
    CHECK(ok_gen);
    CHECK(ok_tmp);
    CHECK_EQ(prev, 6);
    CHECK_EQ(ev.cp, 6);
    /* the journal continues after the last compaction and recovers completely */
    pt_steps(w, t, f, 5, NULL);
    stele_recovery_t info;
    int err;
    char *d = pt_recover_dump(f, FFS_POWER, 0, STELE_SYNC_ALWAYS, 0, &info, &err);
    CHECK_STR(d, wl_proj(w, wl_acked(w)));
    free(d);
    stele_tree_abandon(t);
    wl_free(w);
    ffs_free(f);
    T_END();
}

static void per_013(void)
{
    T_BEGIN("T-PER-013", "recovery uses journal.tmp when it continues the sequence");
    stele_recovery_t info;
    evlog_t ev;
    stele_tree_t *t, *t2;
    ffs_t *f;
    char *d;

    /* row 2 of the crash table: killed after step 1 and some writes into journal.tmp */
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_ALWAYS), 0);
    wl_t *w = wl_new(SEED + 13);
    pt_steps(w, t, f, 30, NULL);
    CHECK_EQ(stele_compact(t), 0);
    pt_steps(w, t, f, 10, NULL);
    CHECK_EQ(stele_compact_begin(t), 0);
    pt_steps(w, t, f, 12, NULL);
    CHECK(ffs_exists(f, PT_DIR "/journal.tmp"));
    ffs_t *c = ffs_clone(f, FFS_POWER, 0);
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(c, STELE_SYNC_ALWAYS, 0, &ev, &t2, &info), 0);
    d = tree_dump(t2);
    CHECK_STR(d, wl_proj(w, wl_acked(w)));
    free(d);
    CHECK_EQ(info.result, STELE_RC_OK);          /* nothing discarded */
    CHECK_EQ(info.compacted, 1);
    CHECK(!ffs_exists(c, PT_DIR "/journal.tmp"));
    CHECK_EQ(count_prefix(c, PT_DIR "/quarantine/"), 0);
    stele_jinfo_t ji;
    stele_journal_info(t2, &ji);
    CHECK_EQ(ji.records, 0);                     /* start-up compaction left an empty journal */
    CHECK_EQ(ji.snap_gen, 3);                    /* 1 (first), 2 (interrupted one, finished), 3 (start-up) */
    stele_tree_abandon(t2);
    ffs_free(c);

    /* row 3: snapshot installed, journal.tmp not yet renamed */
    ffs_inject(f, FFS_OP_RENAME, 2, EIO, 0, 1);   /* the second rename of the finish fails */
    CHECK_EQ(stele_compact_finish(t), EIO);
    ffs_clear_faults(f);
    uint64_t sg;
    CHECK_EQ(read_snap_gen(f, &sg), 0);
    CHECK_EQ(sg, 2);
    pt_steps(w, t, f, 7, NULL);
    c = ffs_clone(f, FFS_POWER, 0);
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(c, STELE_SYNC_ALWAYS, 0, &ev, &t2, &info), 0);
    d = tree_dump(t2);
    CHECK_STR(d, wl_proj(w, wl_acked(w)));
    free(d);
    CHECK_EQ(info.gen, 2);
    CHECK_EQ(info.result, STELE_RC_OK);
    CHECK_EQ(count_prefix(c, PT_DIR "/quarantine/"), 0);
    stele_tree_abandon(t2);
    ffs_free(c);

    /* the retry finishes the interrupted step 4 */
    CHECK_EQ(stele_compact_finish(t), 0);
    stele_journal_info(t, &ji);
    CHECK(!ji.compacting && !ji.has_tmp);
    CHECK(!ffs_exists(f, PT_DIR "/journal.tmp"));
    stele_tree_abandon(t);
    wl_free(w);
    ffs_free(f);

    /* a journal.tmp that does not continue the sequence is quarantined and not used */
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_ALWAYS), 0);
    w = wl_new(SEED + 14);
    pt_steps(w, t, f, 20, NULL);
    uint8_t hdr[40];
    stele_jhdr_encode(hdr, 1, 999);                /* right generation, wrong base_seq */
    ffs_t *k = ffs_clone(f, FFS_KILL, 0);
    ffs_put(k, PT_DIR "/journal.tmp", hdr, sizeof hdr);
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(k, STELE_SYNC_ALWAYS, 0, &ev, &t2, &info), 0);
    d = tree_dump(t2);
    CHECK_STR(d, wl_proj(w, wl_acked(w)));
    free(d);
    CHECK_EQ(info.result, STELE_RC_TRUNCATED);
    CHECK_EQ(info.torn, 40);
    CHECK_EQ(count_prefix(k, PT_DIR "/quarantine/journal.tmp."), 1);
    stele_tree_abandon(t2);
    ffs_free(k);
    stele_tree_abandon(t);
    wl_free(w);
    ffs_free(f);
    T_END();
}

static void per_014(void)
{
    T_BEGIN("T-PER-014", "orderly shutdown leaves a snapshot and an empty journal");
    ffs_t *f;
    evlog_t ev;
    stele_tree_t *t, *t2;
    stele_recovery_t info;
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_GROUP), 0);
    wl_t *w = wl_new(SEED + 15);
    pt_steps(w, t, f, 80, NULL);
    CHECK_EQ(stele_tree_close(t), 0);
    CHECK_EQ(ffs_size(f, PT_DIR "/journal"), 40);
    CHECK(ffs_size(f, PT_DIR "/snapshot") > 72);
    CHECK(!ffs_exists(f, PT_DIR "/journal.tmp"));
    CHECK(!ffs_exists(f, PT_DIR "/snapshot.tmp"));
    uint8_t *m;
    size_t mn;
    CHECK_EQ(ffs_get(f, PT_DIR "/meta", &m, &mn), 0);
    CHECK(mn > 0 && strstr((char *)m, "clean=1") != NULL);
    free(m);
    /* the next start has nothing to replay and does not compact */
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(f, STELE_SYNC_GROUP, 0, &ev, &t2, &info), 0);
    CHECK_EQ(info.clean, 1);
    CHECK_EQ(info.replayed, 0);
    CHECK_EQ(info.compacted, 0);
    CHECK_EQ(ev.cp, 0);
    char *d = tree_dump(t2);
    CHECK_STR(d, wl_proj(w, wl_acked(w)));
    free(d);
    /* killed instead of stopped: next start sees clean=0 and compacts */
    ffs_t *c = ffs_clone(f, FFS_KILL, 0);
    stele_tree_abandon(t2);
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(c, STELE_SYNC_GROUP, 0, &ev, &t2, &info), 0);
    CHECK_EQ(info.clean, 0);
    CHECK_EQ(info.compacted, 1);
    CHECK_EQ(ev.cp, 1);
    stele_tree_abandon(t2);
    ffs_free(c);
    wl_free(w);
    ffs_free(f);
    T_END();
}

static void per_015(void)
{
    T_BEGIN("T-PER-015", "ENOSPC on append: write fails, tree unchanged, journal_error emitted, non-persistent writes still work");
    ffs_t *f;
    evlog_t ev;
    stele_tree_t *t;
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_GROUP), 0);
    stele_node_t *o = NULL, *np = NULL;
    CHECK_EQ(stele_tree_create(t, "p", 0600, 0, 0, 0, NULL, &o), 0);
    CHECK_EQ(stele_tree_create(t, "np", 0600, 0, 0, STELE_CREATE_NOPERSIST, NULL, &np), 0);
    CHECK_EQ(th_write(t, o, "a::1\n"), 0);
    char *before = tree_dump(t);
    long size_before = ffs_size(f, PT_DIR "/journal");
    uint64_t seq_before = t->last_seq;

    ffs_inject(f, FFS_OP_WRITE, 1, ENOSPC, 17, 1);          /* 17 bytes land, then ENOSPC */
    CHECK_EQ(th_write(t, o, "a::2\nb::3\n"), ENOSPC);
    CHECK_STR(th_attr(o, "a"), "1");
    CHECK(stele_node_attr(o, "b") == NULL);
    CHECK_EQ(t->last_seq, seq_before);
    CHECK_EQ(ffs_size(f, PT_DIR "/journal"), size_before);  /* partial record removed */
    CHECK_EQ(ev.err, 1);
    CHECK_STR(ev.last_err_op, "append");
    CHECK_EQ(ev.last_err.err, ENOSPC);
    char *after = tree_dump(t);
    CHECK_STR(before, after);
    free(after);
    CHECK_EQ(th_write(t, np, "x::1\n"), 0);                /* non-persistent still works */
    CHECK_EQ(ffs_size(f, PT_DIR "/journal"), size_before);
    CHECK_EQ(th_write(t, o, "a::2\n"), 0);                 /* the next attempt works */
    CHECK_EQ(t->last_seq, seq_before + 1);
    stele_jinfo_t ji;
    stele_journal_info(t, &ji);
    CHECK(!ji.failed);

    /* the journal on disk is clean: recover and compare */
    stele_recovery_t info;
    int err;
    char *d = pt_recover_dump(f, FFS_KILL, 0, STELE_SYNC_GROUP, 0, &info, &err);
    CHECK_EQ(info.result, STELE_RC_OK);
    CHECK(d && strstr(d, "A p a [] 2\n") != NULL);
    free(d);
    free(before);

    /* ftruncate fails as well: journal failed state */
    ffs_inject(f, FFS_OP_WRITE, 1, EIO, 5, 1);
    ffs_inject(f, FFS_OP_FTRUNCATE, 1, EIO, 0, 1);
    CHECK_EQ(th_write(t, o, "a::3\n"), EIO);
    CHECK_STR(ev.last_err_op, "truncate");
    stele_journal_info(t, &ji);
    CHECK(ji.failed);
    ffs_clear_faults(f);
    CHECK_EQ(th_write(t, o, "a::4\n"), EIO);               /* every persistent write fails */
    CHECK_EQ(stele_tree_create(t, "q", 0600, 0, 0, 0, NULL, NULL), EIO);
    CHECK_STR(th_attr(o, "a"), "2");
    CHECK_EQ(th_write(t, np, "x::2\n"), 0);                /* non-persistent writes continue */
    CHECK_EQ(stele_tree_create(t, "np2", 0600, 0, 0, STELE_CREATE_NOPERSIST, NULL, NULL), 0);
    CHECK_EQ(stele_journal_sync(t), EIO);
    CHECK_EQ(stele_compact(t), EIO);
    stele_tree_abandon(t);
    ffs_free(f);

    /* a failing fsync in always mode is also a failed journal */
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_ALWAYS), 0);
    CHECK_EQ(stele_tree_create(t, "p", 0600, 0, 0, 0, NULL, &o), 0);
    ffs_inject(f, FFS_OP_FSYNC, 1, EIO, 0, 1);
    CHECK_EQ(th_write(t, o, "a::1\n"), EIO);
    CHECK_STR(ev.last_err_op, "fsync");
    stele_journal_info(t, &ji);
    CHECK(ji.failed);
    CHECK_EQ(th_write(t, o, "a::2\n"), EIO);
    stele_tree_abandon(t);
    ffs_free(f);
    T_END();
}

static void per_016(void)
{
    T_BEGIN("T-PER-016", "start-up with a full 64 MiB snapshot and a 4 MiB journal completes and recovers the expected state");
    enum { NOBJ = 1024, VLEN = 32700 };
    stele_limits_t lim;
    stele_limits_default(&lim);
    lim.mem = 96ull * 1024 * 1024;   /* the default 64 MiB limit is too small for 64 MiB of data plus overhead */
    ffs_t *f = ffs_new();
    evlog_t ev;
    memset(&ev, 0, sizeof ev);
    stele_persist_opts_t o;
    pt_opts(&o, f, &ev, STELE_SYNC_GROUP);
    o.limits = &lim;
    stele_tree_t *t;
    CHECK_EQ(stele_tree_open(&o, &t, NULL), 0);
    char *val = malloc(VLEN + 64);
    char *text = malloc(VLEN + 64);
    int ok = 1;
    for (int i = 0; i < NOBJ; i++) {
        char path[32];
        stele_node_t *n = NULL;
        snprintf(path, sizeof path, "obj%d", i);
        ok &= stele_tree_create(t, path, 0600, 0, 0, 0, NULL, &n) == 0;
        for (int a = 0; a < 2; a++) {
            memset(val, (char)('a' + (i + a) % 26), VLEN);
            snprintf(text, VLEN + 64, "attr%d::%.*s\n", a, VLEN, val);
            ok &= th_write(t, n, text) == 0;
        }
    }
    CHECK(ok);
    CHECK_EQ(stele_compact(t), 0);
    long snap = ffs_size(f, PT_DIR "/snapshot");
    T_DIAG("snapshot size %ld bytes (%.1f MiB)", snap, (double)snap / (1024.0 * 1024.0));
    CHECK(snap >= 63l * 1024 * 1024);
    /* 4 MiB of journal: rewrite attr0 of 128 objects with new values */
    for (int i = 0; i < 129; i++) {
        char path[32];
        snprintf(path, sizeof path, "obj%d", i);
        stele_node_t *n = stele_tree_lookup(t, path);
        memset(val, 'A' + i % 26, VLEN);
        snprintf(text, VLEN + 64, "attr0::%.*s\n", VLEN, val);
        ok &= th_write(t, n, text) == 0;
    }
    CHECK(ok);
    stele_jinfo_t ji;
    stele_journal_info(t, &ji);
    T_DIAG("journal size %llu bytes, %llu records", (unsigned long long)ji.size,
           (unsigned long long)ji.records);
    CHECK(ji.size >= 4u * 1024 * 1024);
    stele_journal_sync(t);
    ffs_t *c = ffs_clone(f, FFS_POWER, 0);
    stele_tree_abandon(t);
    ffs_free(f);

    stele_recovery_t info;
    memset(&ev, 0, sizeof ev);
    pt_opts(&o, c, &ev, STELE_SYNC_GROUP);
    o.limits = &lim;
    CHECK_EQ(stele_tree_open(&o, &t, &info), 0);
    CHECK_EQ(info.replayed, 129);
    CHECK_EQ(info.result, STELE_RC_OK);
    int bad = 0;
    for (int i = 0; i < NOBJ; i++) {
        char path[32];
        snprintf(path, sizeof path, "obj%d", i);
        stele_node_t *n = stele_tree_lookup(t, path);
        for (int a = 0; a < 2; a++) {
            char name[8];
            snprintf(name, sizeof name, "attr%d", a);
            const stele_attr_t *at = n ? stele_node_attr(n, name) : NULL;
            char want = (char)('a' + (i + a) % 26);
            if (a == 0 && i < 129)
                want = (char)('A' + i % 26);
            if (!at || at->vlen != VLEN || at->value[0] != want || at->value[VLEN - 1] != want)
                bad++;
        }
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(t->nobjects, NOBJ);
    stele_tree_abandon(t);
    ffs_free(c);
    free(val);
    free(text);
    T_END();
}

static void per_017h(void)
{
    T_BEGIN("T-PER-017h", "host part of T-PER-017: -S none makes no file-system call at all");
    ffs_t *f = ffs_new();
    evlog_t ev;
    memset(&ev, 0, sizeof ev);
    stele_tree_t *t;
    stele_recovery_t info;
    CHECK_EQ(pt_open(f, STELE_SYNC_NONE, 0, &ev, &t, &info), 0);
    ffs_reset_calls(f);
    wl_t *w = wl_new(SEED + 17);
    pt_steps(w, t, f, 100, NULL);
    CHECK_EQ(stele_journal_sync(t), 0);
    CHECK_EQ(stele_journal_tick(t, 1000000000ull), 0);
    CHECK_EQ(stele_compact(t), 0);

    CHECK_EQ(stele_tree_close(t), 0);
    CHECK_EQ(ffs_calls(f), 0);
    CHECK_EQ(ffs_bytes_written(f), 0);
    CHECK_EQ(ffs_count(f, "/"), 0);
    wl_free(w);
    ffs_free(f);
    T_END();
}

static void per_019(void)
{
    T_BEGIN("T-PER-019", "-R quarantines an invalid snapshot and starts empty");
    ffs_t *f;
    evlog_t ev;
    stele_tree_t *t;
    stele_recovery_t info;
    CHECK_EQ(open_fresh(&f, &ev, &t, STELE_SYNC_GROUP), 0);
    wl_t *w = wl_new(SEED + 19);
    pt_steps(w, t, f, 60, NULL);
    CHECK_EQ(stele_tree_close(t), 0);
    uint8_t *snap;
    size_t sn;
    CHECK_EQ(ffs_get(f, PT_DIR "/snapshot", &snap, &sn), 0);

    /* each kind of damage makes the snapshot invalid */
    static const long offs[] = {3, 20, 47, 48, 60, 200, -30, -5};
    int refused = 0, total = 0;
    for (size_t i = 0; i < sizeof offs / sizeof *offs; i++) {
        long off = offs[i] < 0 ? (long)sn + offs[i] : offs[i];
        ffs_t *c = ffs_clone(f, FFS_KILL, 0);
        ffs_flip_bit(c, PT_DIR "/snapshot", (size_t)off, 1);
        memset(&ev, 0, sizeof ev);
        total++;
        refused += pt_open(c, STELE_SYNC_GROUP, 0, &ev, &t, &info) == EBADMSG;
        ffs_free(c);
    }
    CHECK_EQ(refused, total);

    ffs_t *c = ffs_clone(f, FFS_KILL, 0);
    ffs_flip_bit(c, PT_DIR "/snapshot", 100, 5);
    uint8_t *bad;
    size_t bn;
    CHECK_EQ(ffs_get(c, PT_DIR "/snapshot", &bad, &bn), 0);
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(c, STELE_SYNC_GROUP, 1, &ev, &t, &info), 0);
    CHECK_EQ(info.result, STELE_RC_RESCUED);
    CHECK_EQ(t->nobjects + t->ndirs, 0);
    CHECK_EQ(ev.last_rc.result, STELE_RC_RESCUED);
    char qn[160];
    snprintf(qn, sizeof qn, PT_DIR "/quarantine/snapshot.0.0.%llu", (unsigned long long)info.boot);
    uint8_t *q;
    size_t qlen;
    CHECK_EQ(ffs_get(c, qn, &q, &qlen), 0);
    CHECK(qlen == bn && memcmp(q, bad, bn) == 0);
    free(q);
    free(bad);
    /* the new tree works and persists */
    stele_node_t *o = NULL;
    CHECK_EQ(stele_tree_create(t, "fresh", 0600, 0, 0, 0, NULL, &o), 0);
    CHECK_EQ(th_write(t, o, "a::1\n"), 0);
    CHECK_EQ(stele_tree_close(t), 0);
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(c, STELE_SYNC_GROUP, 0, &ev, &t, &info), 0);
    CHECK(stele_tree_lookup(t, "fresh") != NULL);
    CHECK_EQ(t->nobjects, 1);
    stele_tree_abandon(t);
    ffs_free(c);
    free(snap);
    wl_free(w);
    ffs_free(f);
    T_END();
}

int main(void)
{
    TAP_START("persist");
    T_DIAG("seed base %llu (workloads use seed + test number)", (unsigned long long)SEED);
    per_001();
    per_002();
    per_003();
    per_004();
    per_005();
    per_006_to_010();
    per_011();
    per_012();
    per_013();
    per_014();
    per_015();
    per_016();
    T_SKIP("T-PER-017", "-S none writes nothing under /var/stele",
           "target-only (needs the QNX guest); host part is T-PER-017h");
    per_017h();
    T_SKIP("T-PER-018", "a second steled on the same directory exits with the lock error",
           "target-only (needs the QNX guest and the steled binary); host part is in T-PER-001");
    per_019();
    return tap_finish();
}
