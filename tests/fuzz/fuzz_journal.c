/* Recovers arbitrary bytes as journal and snapshot files, and as a tail
 * appended to a valid journal. CRC32 checks mean the fuzzer mostly exercises
 * the rejection paths; it does not construct valid records. */
#include <stdlib.h>
#include <string.h>

#include "../support/pt.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static void try_open(ffs_t *f, int rescue)
{
    evlog_t ev = {0};
    stele_tree_t *t = NULL;
    stele_recovery_t info;

    if (pt_open(f, STELE_SYNC_NONE, rescue, &ev, &t, &info) == 0 && t)
        stele_tree_abandon(t);
}

static void try_file(const char *name, const uint8_t *data, size_t size, int rescue)
{
    ffs_t *f = ffs_new();

    ffs_mkdirs(f, PT_DIR);
    ffs_put(f, name, data, size);
    try_open(f, rescue);
    ffs_free(f);
}

static void try_tail(const uint8_t *data, size_t size, int rescue)
{
    ffs_t *f = ffs_new();
    evlog_t ev = {0};
    stele_tree_t *t = NULL;
    stele_recovery_t info;
    uint8_t *j = NULL;
    size_t n = 0;
    uint8_t *all;

    ffs_mkdirs(f, PT_DIR);
    if (pt_open(f, STELE_SYNC_NONE, 0, &ev, &t, &info) == 0 && t)
        stele_tree_abandon(t);
    if (ffs_get(f, PT_DIR "/journal", &j, &n) == 0 && (all = malloc(n + size + 1)) != NULL) {
        memcpy(all, j, n);
        memcpy(all + n, data, size);
        ffs_put(f, PT_DIR "/journal", all, n + size);
        free(all);
        try_open(f, rescue);
    }
    free(j);
    ffs_free(f);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size > (1u << 20))
        return 0;
    try_file(PT_DIR "/journal", data, size, 0);
    try_file(PT_DIR "/journal", data, size, 1);
    try_file(PT_DIR "/snapshot", data, size, 1);
    try_tail(data, size, 0);
    try_tail(data, size, 1);
    return 0;
}
