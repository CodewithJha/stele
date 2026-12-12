/* SPDX-License-Identifier: Apache-2.0 */
/* Host power-cut tests: T-PC-001 to T-PC-003 (TESTING.md section 6.1), and
 * T-PC-004 to T-PC-007, which Stele adds for the cases the document names
 * but does not number. The expected state always comes from the reference
 * model (tests/support/model.c) and from the file sizes the test itself
 * observed while writing, never from the state of the recovered tree. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../support/helpers.h"
#include "../support/pt.h"
#include "../tap.h"

#define SEED 20261207ull

static jlog_t JL;

/* Builds a journal of exactly nrec records (all acknowledged, fresh
 * directory, generation 0) and returns the state a kill would leave. */
static ffs_t *build_base(uint64_t seed, int nrec, wl_t **wout)
{
    ffs_t *f = ffs_new();
    evlog_t ev;
    stele_tree_t *t = NULL;
    memset(&ev, 0, sizeof ev);
    memset(&JL, 0, sizeof JL);
    JL.end[0] = STELE_JHDR_SIZE;
    if (pt_open(f, STELE_SYNC_GROUP, 0, &ev, &t, NULL) != 0)
        return NULL;
    wl_t *w = wl_new(seed);
    while (JL.n < nrec)
        pt_steps(w, t, f, 1, &JL);
    stele_journal_sync(t);
    ffs_t *c = ffs_clone(f, FFS_KILL, 0);
    stele_tree_abandon(t);
    ffs_free(f);
    *wout = w;
    return c;
}

/* ---------------------------------------------------------------------------- */

static long total_offsets, total_failures;

static void pc_001(void)
{
    T_BEGIN("T-PC-001", "truncation at every byte offset of a 1000-record journal recovers the expected prefix");
    wl_t *w;
    ffs_t *base = build_base(SEED, 1000, &w);
    CHECK(base != NULL);
    uint8_t *jd;
    size_t jn;
    CHECK_EQ(ffs_get(base, PT_DIR "/journal", &jd, &jn), 0);
    CHECK_EQ(JL.n, 1000);
    CHECK_EQ((long)jn, JL.end[1000]);
    T_DIAG("T-PC-001 seed %llu, journal %zu bytes, %d records, %d acknowledged changes",
           (unsigned long long)SEED, jn, JL.n, wl_acked(w));

    long offsets = 0, failures = 0, boundaries = 0, torn_cases = 0;
    int k = 0;
    for (size_t off = STELE_JHDR_SIZE; off <= jn; off++) {
        while (k < JL.n && (size_t)JL.end[k + 1] <= off)
            k++;
        ffs_t *c = ffs_clone(base, FFS_KILL, 0);
        ffs_truncate_file(c, PT_DIR "/journal", off);
        evlog_t ev;
        stele_tree_t *t = NULL;
        stele_recovery_t info;
        memset(&ev, 0, sizeof ev);
        int rc = pt_open(c, STELE_SYNC_GROUP, 0, &ev, &t, &info), bad = 0;
        long torn = (long)off - JL.end[k];
        if (rc != 0) {
            bad = 1;
        } else {
            char *d = tree_dump(t);
            bad |= strcmp(d, wl_proj(w, JL.proj[k])) != 0;
            free(d);
            bad |= info.replayed != (uint64_t)k;
            bad |= info.torn != (uint64_t)torn;
            bad |= info.result != (torn ? STELE_RC_TRUNCATED : STELE_RC_OK);
            if (torn) {
                char qn[160];
                uint8_t *q;
                size_t ql;
                snprintf(qn, sizeof qn, PT_DIR "/quarantine/journal.0.%ld.%llu", JL.end[k],
                         (unsigned long long)info.boot);
                if (ffs_get(c, qn, &q, &ql) != 0) {
                    bad = 1;
                } else {
                    bad |= ql != (size_t)torn || memcmp(q, jd + JL.end[k], ql) != 0;
                    free(q);
                }
                torn_cases++;
            } else {
                bad |= ffs_count(c, PT_DIR "/quarantine/") != 0;
                boundaries++;
            }
            stele_tree_abandon(t);
        }
        if (bad) {
            failures++;
            if (failures <= 5)
                T_DIAG("T-PC-001 failure at offset %zu (k=%d)", off, k);
        }
        offsets++;
        ffs_free(c);
    }
    T_DIAG("T-PC-001 offsets verified %ld (record boundaries %ld, torn %ld), failures %ld",
           offsets, boundaries, torn_cases, failures);
    CHECK_EQ(offsets, (long)(jn - STELE_JHDR_SIZE + 1));
    CHECK_EQ(boundaries, 1001);
    CHECK_EQ(failures, 0);
    total_offsets = offsets;
    total_failures = failures;
    free(jd);
    wl_free(w);
    ffs_free(base);
    T_END();
}

static void pc_002(void)
{
    T_BEGIN("T-PC-002", "10 000 single-bit flips: recovery stops at the damaged record, prefix holds");
    wl_t *w;
    ffs_t *base = build_base(SEED + 2, 1000, &w);
    uint8_t *jd;
    size_t jn;
    CHECK_EQ(ffs_get(base, PT_DIR "/journal", &jd, &jn), 0);
    uint64_t rs = SEED + 2002;
    T_DIAG("T-PC-002 seed %llu", (unsigned long long)(SEED + 2002));
    long runs = 0, failures = 0;
    stele_alloc_max_reset();
    for (int i = 0; i < 10000; i++) {
        int rec = 1 + (int)(rng_next(&rs) % (uint64_t)JL.n);          /* 1-based damaged record */
        size_t start = (size_t)JL.end[rec - 1], end = (size_t)JL.end[rec];
        size_t byte = start + (size_t)(rng_next(&rs) % (end - start));
        int bit = (int)(rng_next(&rs) % 8);
        ffs_t *c = ffs_clone(base, FFS_KILL, 0);
        ffs_flip_bit(c, PT_DIR "/journal", byte, bit);
        evlog_t ev;
        stele_tree_t *t = NULL;
        stele_recovery_t info;
        memset(&ev, 0, sizeof ev);
        int rc = pt_open(c, STELE_SYNC_GROUP, 0, &ev, &t, &info), bad = 0;
        if (rc != 0) {
            bad = 1;
        } else {
            char *d = tree_dump(t);
            bad |= strcmp(d, wl_proj(w, JL.proj[rec - 1])) != 0;
            free(d);
            bad |= info.replayed != (uint64_t)(rec - 1);
            bad |= info.torn != jn - start;
            bad |= info.result != STELE_RC_TRUNCATED;
            char qn[160];
            uint8_t *q;
            size_t ql;
            snprintf(qn, sizeof qn, PT_DIR "/quarantine/journal.0.%zu.%llu", start,
                     (unsigned long long)info.boot);
            if (ffs_get(c, qn, &q, &ql) != 0) {
                bad = 1;
            } else {
                uint8_t *want = malloc(jn - start);
                memcpy(want, jd + start, jn - start);
                want[byte - start] ^= (uint8_t)(1u << bit);
                bad |= ql != jn - start || memcmp(q, want, ql) != 0;
                free(want);
                free(q);
            }
            stele_tree_abandon(t);
        }
        failures += bad;
        runs++;
        ffs_free(c);
    }
    CHECK(stele_alloc_max() <= 262144);
    T_DIAG("T-PC-002 runs %ld, failures %ld, largest single allocation %zu bytes", runs,
           failures, stele_alloc_max());
    CHECK_EQ(runs, 10000);
    CHECK_EQ(failures, 0);
    free(jd);
    wl_free(w);
    ffs_free(base);
    T_END();
}

/* ---- compaction crash points -------------------------------------------------- */

typedef struct run_result {
    ffs_t *f;
    int acked;
    const char *maybe;      /* projection if the failing change was applied (owned by w) */
    wl_t *w;
    long calls;
    int crashed;
} run_result_t;

/* Plain workload steps, stopping when the file system has crashed. */
static void steps_until(wl_t *w, stele_tree_t *t, ffs_t *f, int n)
{
    for (int target = wl_acked(w) + n, tries = 0; wl_acked(w) < target && tries < n * 4; tries++) {
        if (ffs_crashed(f))
            return;
        wl_step(w, t);
    }
}

/* Journal, snapshot, compact; then crash_at calls into a second compaction
 * with writers running between its two halves. */
static void compaction_run(uint64_t seed, int sync, long crash_at, run_result_t *r)
{
    ffs_t *f = ffs_new();
    evlog_t ev;
    stele_tree_t *t = NULL;
    memset(&ev, 0, sizeof ev);
    memset(r, 0, sizeof *r);
    pt_open(f, sync, 0, &ev, &t, NULL);
    wl_t *w = wl_new(seed);
    steps_until(w, t, f, 40);
    stele_compact(t);
    steps_until(w, t, f, 20);
    ffs_crash_after(f, crash_at);
    stele_compact_begin(t);
    steps_until(w, t, f, 8);
    stele_compact_finish(t);
    steps_until(w, t, f, 6);
    r->calls = ffs_calls(f);
    r->crashed = ffs_crashed(f);
    r->acked = wl_acked(w);
    r->maybe = wl_maybe(w);
    r->f = f;
    r->w = w;
    stele_tree_abandon(t);
}

static int state_ok(wl_t *w, const char *d, int acked, const char *maybe)
{
    return d && (strcmp(d, wl_proj(w, acked)) == 0 || (maybe && strcmp(d, maybe) == 0));
}

static void pc_003(void)
{
    T_BEGIN("T-PC-003", "compaction crash points: after each file-system call, kill and power cut (with and without torn tails)");
    long cases = 0, failures = 0, points = 0;
    for (int sync = STELE_SYNC_ALWAYS; sync <= STELE_SYNC_GROUP; sync++) {
        run_result_t dry;
        compaction_run(SEED + 3, sync, 0, &dry);
        long total = dry.calls;
        CHECK(total > 20);
        wl_free(dry.w);
        ffs_free(dry.f);
        for (long k = 1; k <= total + 1; k++) {
            run_result_t r;
            compaction_run(SEED + 3, sync, k, &r);
            points++;
            /* group mode only promises survival of what was fsynced, so power cuts are checked for always */
            static const int modes[] = {FFS_KILL, FFS_POWER, FFS_POWER_TORN, FFS_POWER_TORN};
            for (int m = 0; m < 4; m++) {
                if (sync == STELE_SYNC_GROUP && modes[m] != FFS_KILL)
                    continue;
                stele_recovery_t info;
                int err;
                char *d = pt_recover_dump(r.f, modes[m], (uint64_t)(k * 7 + m), sync, 0, &info, &err);
                cases++;
                if (!state_ok(r.w, d, r.acked, r.maybe)) {
                    failures++;
                    T_DIAG("T-PC-003 failure: sync %d, crash after call %ld, mode %d, acked %d, error %d",
                           sync, k, modes[m], r.acked, err);
                }
                free(d);
            }
            wl_free(r.w);
            ffs_free(r.f);
        }
    }
    T_DIAG("T-PC-003 crash points %ld (both sync modes), recoveries checked %ld, failures %ld",
           points, cases, failures);
    CHECK(cases > 100);
    CHECK_EQ(failures, 0);
    T_END();
}

/* The recovery itself is crash safe: crash after each call of a start-up
 * that has to truncate a tail and compact. */
static void pc_004(void)
{
    T_BEGIN("T-PC-004", "a crash at any call during start-up recovery (truncate, compact) is itself recoverable");
    wl_t *w;
    ffs_t *base = build_base(SEED + 4, 80, &w);
    CHECK(base != NULL);
    size_t cut = (size_t)JL.end[61] - 9;                  /* torn 62nd record */
    ffs_truncate_file(base, PT_DIR "/journal", cut);
    int want = JL.proj[60];                              /* 60 complete records remain */
    /* dry run to count calls of a full start-up */
    ffs_t *c = ffs_clone(base, FFS_KILL, 0);
    ffs_crash_after(c, 0);
    evlog_t ev;
    stele_tree_t *t;
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(c, STELE_SYNC_GROUP, 0, &ev, &t, NULL), 0);
    long total = ffs_calls(c);
    stele_tree_abandon(t);
    ffs_free(c);
    CHECK(total > 15);
    long cases = 0, failures = 0;
    for (long k = 1; k <= total; k++) {
        c = ffs_clone(base, FFS_KILL, 0);
        ffs_crash_after(c, k);
        memset(&ev, 0, sizeof ev);
        t = NULL;
        if (pt_open(c, STELE_SYNC_GROUP, 0, &ev, &t, NULL) == 0 && t)
            stele_tree_abandon(t);
        static const int modes[] = {FFS_KILL, FFS_POWER, FFS_POWER_TORN};
        for (int m = 0; m < 3; m++) {
            stele_recovery_t info;
            int err;
            char *d = pt_recover_dump(c, modes[m], (uint64_t)(k + 100 * m), STELE_SYNC_GROUP, 0,
                                      &info, &err);
            cases++;
            /* the damaged journal was fsynced before the crash model started, so every mode must give the prefix */
            if (!d || strcmp(d, wl_proj(w, want)) != 0) {
                failures++;
                T_DIAG("T-PC-004 failure: crash after call %ld, mode %d, error %d", k, modes[m], err);
            }
            free(d);
        }
        ffs_free(c);
    }
    T_DIAG("T-PC-004 start-up calls %ld, recoveries checked %ld, failures %ld", total, cases, failures);
    CHECK_EQ(failures, 0);
    wl_free(w);
    ffs_free(base);
    T_END();
}

/* Crash after every file-system call of plain appends. */
static void pc_005(void)
{
    T_BEGIN("T-PC-005", "a crash after any file-system call of plain writes recovers acknowledged writes (kill, and power cut with -S always)");
    long cases = 0, failures = 0;
    for (int sync = STELE_SYNC_ALWAYS; sync <= STELE_SYNC_GROUP; sync++) {
        long total = 0;
        for (long k = 0; k <= 400; k++) {
            ffs_t *f = ffs_new();
            evlog_t ev;
            stele_tree_t *t = NULL;
            memset(&ev, 0, sizeof ev);
            pt_open(f, sync, 0, &ev, &t, NULL);
            wl_t *w = wl_new(SEED + 5);
            ffs_crash_after(f, k);
            steps_until(w, t, f, 60);
            if (k == 0)
                total = ffs_calls(f);
            int acked = wl_acked(w);
            const char *maybe = wl_maybe(w);
            static const int modes[] = {FFS_KILL, FFS_POWER, FFS_POWER_TORN};
            for (int m = 0; m < 3; m++) {
                if (sync == STELE_SYNC_GROUP && m > 0)
                    continue;
                stele_recovery_t info;
                int err;
                char *d = pt_recover_dump(f, modes[m], (uint64_t)k, sync, 0, &info, &err);
                cases++;
                if (!state_ok(w, d, acked, maybe)) {
                    failures++;
                    T_DIAG("T-PC-005 failure: sync %d, crash after call %ld, mode %d", sync, k, modes[m]);
                }
                free(d);
            }
            stele_tree_abandon(t);
            wl_free(w);
            ffs_free(f);
            if (k > total + 1 && k > 0)
                break;
        }
    }
    T_DIAG("T-PC-005 recoveries checked %ld, failures %ld", cases, failures);
    CHECK(cases > 200);
    CHECK_EQ(failures, 0);
    T_END();
}

/* A damaged snapshot is never loaded partially. */
static void pc_006(void)
{
    T_BEGIN("T-PC-006", "any truncation or bit flip of a snapshot makes it invalid; -R then starts empty");
    ffs_t *f = ffs_new();
    evlog_t ev;
    stele_tree_t *t;
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(f, STELE_SYNC_GROUP, 0, &ev, &t, NULL), 0);
    wl_t *w = wl_new(SEED + 6);
    pt_steps(w, t, f, 45, NULL);
    CHECK_EQ(stele_tree_close(t), 0);
    uint8_t *sd;
    size_t sn;
    CHECK_EQ(ffs_get(f, PT_DIR "/snapshot", &sd, &sn), 0);
    long cases = 0, accepted = 0, rescue_bad = 0;
    for (size_t len = 0; len < sn; len++) {
        ffs_t *c = ffs_clone(f, FFS_KILL, 0);
        ffs_truncate_file(c, PT_DIR "/snapshot", len);
        stele_recovery_t info;
        int err;
        char *d = pt_recover_dump(c, FFS_KILL, 0, STELE_SYNC_GROUP, 0, &info, &err);
        accepted += d != NULL;
        free(d);
        d = pt_recover_dump(c, FFS_KILL, 0, STELE_SYNC_GROUP, 1, &info, &err);
        rescue_bad += !(d && d[0] == '\0' && info.result == STELE_RC_RESCUED);
        free(d);
        ffs_free(c);
        cases++;
    }
    for (size_t byte = 0; byte < sn; byte++) {
        ffs_t *c = ffs_clone(f, FFS_KILL, 0);
        ffs_flip_bit(c, PT_DIR "/snapshot", byte, (int)(byte % 8));
        stele_recovery_t info;
        int err;
        char *d = pt_recover_dump(c, FFS_KILL, 0, STELE_SYNC_GROUP, 0, &info, &err);
        accepted += d != NULL;
        free(d);
        ffs_free(c);
        cases++;
    }
    T_DIAG("T-PC-006 snapshot %zu bytes, damaged variants %ld, accepted %ld, -R failures %ld", sn,
           cases, accepted, rescue_bad);
    CHECK_EQ(cases, (long)(2 * sn));
    CHECK_EQ(accepted, 0);
    CHECK_EQ(rescue_bad, 0);
    free(sd);
    wl_free(w);
    ffs_free(f);
    T_END();
}

/* Truncation at every offset of journal.tmp, the file of a cut compaction. */
static void pc_007(void)
{
    T_BEGIN("T-PC-007", "truncation at every offset of journal.tmp after a cut compaction recovers the expected prefix");
    ffs_t *f = ffs_new();
    evlog_t ev;
    stele_tree_t *t;
    memset(&ev, 0, sizeof ev);
    CHECK_EQ(pt_open(f, STELE_SYNC_ALWAYS, 0, &ev, &t, NULL), 0);
    wl_t *w = wl_new(SEED + 7);
    pt_steps(w, t, f, 50, NULL);
    CHECK_EQ(stele_compact_begin(t), 0);
    int at_begin = wl_acked(w);
    long ends[200];
    int proj[200], n = 0;
    ends[0] = STELE_JHDR_SIZE;
    proj[0] = at_begin;
    while (n < 80) {
        uint64_t before = t->last_seq;
        pt_steps(w, t, f, 1, NULL);
        if (t->last_seq != before) {
            n++;
            ends[n] = ffs_size(f, PT_DIR "/journal.tmp");
            proj[n] = wl_acked(w);
        }
    }
    ffs_t *base = ffs_clone(f, FFS_KILL, 0);
    uint8_t *td;
    size_t tn;
    CHECK_EQ(ffs_get(base, PT_DIR "/journal.tmp", &td, &tn), 0);
    long offsets = 0, failures = 0;
    int k = 0;
    for (size_t off = STELE_JHDR_SIZE; off <= tn; off++) {
        while (k < n && (size_t)ends[k + 1] <= off)
            k++;
        ffs_t *c = ffs_clone(base, FFS_KILL, 0);
        ffs_truncate_file(c, PT_DIR "/journal.tmp", off);
        stele_recovery_t info;
        int err;
        char *d = pt_recover_dump(c, FFS_KILL, 0, STELE_SYNC_ALWAYS, 0, &info, &err);
        offsets++;
        if (!d || strcmp(d, wl_proj(w, proj[k])) != 0)
            failures++;
        free(d);
        ffs_free(c);
    }
    T_DIAG("T-PC-007 journal.tmp %zu bytes, %d records, offsets verified %ld, failures %ld", tn, n,
           offsets, failures);
    CHECK_EQ(offsets, (long)(tn - STELE_JHDR_SIZE + 1));
    CHECK_EQ(failures, 0);
    free(td);
    stele_tree_abandon(t);
    wl_free(w);
    ffs_free(base);
    ffs_free(f);
    T_END();
}

int main(void)
{
    TAP_START("powercut");
    pc_001();
    pc_002();
    pc_003();
    pc_004();
    pc_005();
    pc_006();
    pc_007();
    T_DIAG("summary: T-PC-001 offsets verified %ld, failures %ld", total_offsets, total_failures);
    return tap_finish();
}
