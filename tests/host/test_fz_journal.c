/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-014: the seeds and regression inputs of fuzz_journal, run under the
 * test build (and under ASan and UBSan in make asan). T-FZ-020: the record
 * with a zero-length payload found by the first campaign run (D-101). */
#define LLVMFuzzerTestOneInput fz_entry
#include "../fuzz/fuzz_journal.c"

#include "../tap.h"
#include "../fuzz/fz_inputs.h"

/* A record whose header, empty payload and CRC are all valid. Reading the
 * empty payload used to memcpy into a NULL buffer (undefined behaviour). */
static void zero_length_record(void)
{
    ffs_t *f = ffs_new();
    evlog_t ev = {0};
    stele_tree_t *t = NULL;
    stele_recovery_t info;
    uint8_t *j = NULL, *all;
    size_t n = 0;
    uint8_t rec[STELE_REC_OVERHEAD];

    T_BEGIN("T-FZ-020", "journal: a valid record with a zero-length payload is read without a NULL copy");
    ffs_mkdirs(f, PT_DIR);
    CHECK_EQ(pt_open(f, STELE_SYNC_ALWAYS, 0, &ev, &t, &info), 0);
    stele_tree_abandon(t);
    CHECK_EQ(ffs_get(f, PT_DIR "/journal", &j, &n), 0);
    memset(rec, 0, sizeof rec);
    memcpy(rec, "SREC", 4);
    rec[4] = 1;
    rec[5] = STELE_R_OBJ_DELETE;
    stele_put_u64(rec + 12, stele_get_u64(j + 24) + 1);
    stele_put_u32(rec + STELE_REC_HDR_SIZE, stele_crc32(rec, STELE_REC_HDR_SIZE));
    all = malloc(n + sizeof rec);
    memcpy(all, j, n);
    memcpy(all + n, rec, sizeof rec);
    ffs_put(f, PT_DIR "/journal", all, n + sizeof rec);
    free(all);
    free(j);
    memset(&ev, 0, sizeof ev);
    t = NULL;
    CHECK_EQ(pt_open(f, STELE_SYNC_ALWAYS, 0, &ev, &t, &info), 0);
    CHECK(t != NULL);
    CHECK_EQ(info.replayed, 0);            /* an empty payload is not a record: no path */
    CHECK_EQ(info.torn, sizeof rec);
    CHECK_EQ(info.result, STELE_RC_TRUNCATED);
    if (t)
        stele_tree_abandon(t);
    ffs_free(f);
    T_END();
}

int main(void)
{
    TAP_START("test_fz_journal");
    fz_check_target("T-FZ-014", "journal", fz_entry);
    zero_length_record();
    return tap_finish();
}
