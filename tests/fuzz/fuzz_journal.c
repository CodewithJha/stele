/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-003: journal and snapshot recovery. The input is a mode byte and a
 * file image. Plain CRC32 checks would make a byte-flipping fuzzer stop at
 * the first record, so the harness can repair the image before recovery:
 * header CRCs, record CRCs, sequence numbers and the snapshot's counts and
 * trailer are recomputed from whatever the mutated bytes say. The repair is
 * optional (mode bits), so the rejection paths stay reachable as well.
 *
 *   mode & 3   0  the image is journal (header and records)
 *              1  the image is a snapshot file, no journal
 *              2  a valid snapshot of a small tree and a journal made of a
 *                 valid header and the image as its records
 *              3  bytes 1-2 give a length: that many bytes are the snapshot,
 *                 the rest are the records of a journal that matches it
 *   mode & 4      recover with -R (rescue)
 *   mode & 8      repair header and record CRCs
 *   mode & 16     renumber the records so the sequence has no gaps
 *   mode & 32     rebuild the snapshot's counts, trailer and header CRC
 *   mode & 64     after recovery, recover the result again and require the
 *                 same tree (recovery must be repeatable)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../support/pt.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#define REQUIRE(c) do { if (!(c)) { fprintf(stderr, "fuzz_journal: %s (line %d)\n", #c, __LINE__); abort(); } } while (0)
#define M_RESCUE 4
#define M_CRC 8
#define M_SEQ 16
#define M_SNAP 32
#define M_TWICE 64

static ffs_t *base_fs;

static void base_init(void)
{
    evlog_t ev = {0};
    stele_tree_t *t = NULL;
    stele_recovery_t info;
    stele_node_t *n = NULL;
    stele_wbatch_t b;

    base_fs = ffs_new();
    ffs_mkdirs(base_fs, PT_DIR);
    REQUIRE(pt_open(base_fs, STELE_SYNC_ALWAYS, 0, &ev, &t, &info) == 0);
    REQUIRE(stele_tree_mkdir(t, "a", 0755, 0, 0, NULL, NULL) == 0);
    REQUIRE(stele_tree_create(t, "a/x", 0644, 0, 0, 0, NULL, &n) == 0);
    stele_wbatch_init(&b);
    REQUIRE(stele_parse_write("t:n:22.5\n[n]k::v\n", 17, NULL, &b) == 0);
    REQUIRE(stele_apply(t, n, &b, NULL, NULL) == 0);
    stele_wbatch_free(&b);
    REQUIRE(stele_tree_create(t, "a/y", 0644, 0, 0, 0, NULL, NULL) == 0);
    REQUIRE(stele_tree_close(t) == 0);
}

static void rep_header(uint8_t *p, size_t n, size_t crc_at)
{
    if (n >= crc_at + 4)
        stele_put_u32(p + crc_at, stele_crc32(p, crc_at));
}

/* Walks records in [pos, end), recomputing each CRC. seq: first sequence
 * number to give, or (uint64_t)-1 to leave the field alone; same: use seq
 * for every record. Returns the end of the last record that fit. */
static size_t rep_records(uint8_t *p, size_t pos, size_t end, int crc, int renumber,
                          uint64_t seq, int same, uint32_t *nobj, uint32_t *ndir)
{
    while (pos + STELE_REC_OVERHEAD <= end && memcmp(p + pos, "SREC", 4) == 0) {
        uint32_t len = stele_get_u32(p + pos + 8);
        size_t tot;

        if (len > STELE_REC_PAYLOAD_MAX || (tot = STELE_REC_OVERHEAD + (size_t)len) > end - pos)
            break;
        if (renumber) {
            stele_put_u64(p + pos + 12, seq);
            if (!same)
                seq++;
        }
        if (crc)
            stele_put_u32(p + pos + tot - 4, stele_crc32(p + pos, tot - 4));
        if (nobj && p[pos + 5] == STELE_R_OBJ_IMAGE)
            (*nobj)++;
        if (ndir && p[pos + 5] == STELE_R_DIR_CREATE)
            (*ndir)++;
        pos += tot;
    }
    return pos;
}

static void rep_snapshot(uint8_t *p, size_t n, unsigned mode)
{
    uint32_t nobj = 0, ndir = 0;
    uint64_t last;
    size_t end;

    if (n < STELE_SHDR_SIZE + STELE_STRL_SIZE)
        return;
    last = stele_get_u64(p + 24);
    end = n - STELE_STRL_SIZE;
    size_t pos = rep_records(p, STELE_SHDR_SIZE, end, mode & M_CRC, mode & M_SEQ, last, 1, &nobj, &ndir);
    if (mode & M_SNAP) {
        uint32_t crc = stele_crc32(p + STELE_SHDR_SIZE, pos - STELE_SHDR_SIZE);
        uint8_t *tr = p + n - STELE_STRL_SIZE;

        stele_put_u32(p + 32, nobj);
        stele_put_u32(p + 36, ndir);
        memcpy(tr, "STELEEND", 8);
        stele_put_u64(tr + 8, (uint64_t)nobj + ndir);
        stele_put_u32(tr + 16, crc);
        stele_put_u32(tr + 20, stele_crc32(tr, 20));
    }
    if (mode & (M_CRC | M_SNAP))
        rep_header(p, n, 44);
}

static void rep_journal(uint8_t *p, size_t n, unsigned mode)
{
    uint64_t base = n >= STELE_JHDR_SIZE ? stele_get_u64(p + 24) : 0;

    if (n < STELE_JHDR_SIZE)
        return;
    if (mode & M_CRC)
        rep_header(p, n, 36);
    rep_records(p, STELE_JHDR_SIZE, n, mode & M_CRC, mode & M_SEQ, base + 1, 0, NULL, NULL);
}

static char *dump(stele_tree_t *t, size_t *len);

static void put(ffs_t *f, const char *name, const uint8_t *p, size_t n)
{
    char path[64];
    snprintf(path, sizeof path, PT_DIR "/%s", name);
    ffs_put(f, path, p, n);
}

static int recover(ffs_t *f, int rescue, char **text)
{
    evlog_t ev = {0};
    stele_tree_t *t = NULL;
    stele_recovery_t info;
    int rc = pt_open(f, STELE_SYNC_ALWAYS, rescue, &ev, &t, &info);

    if (rc == 0 && t) {
        size_t n;
        *text = dump(t, &n);
        stele_tree_abandon(t);
    }
    return rc;
}

static int by_name(const void *a, const void *b)
{
    return strcmp((*(const stele_node_t *const *)a)->name, (*(const stele_node_t *const *)b)->name);
}

/* Children are listed in name order: a compaction rewrites a directory with
 * its subdirectories first, so sibling order is not preserved by recovery. */
static void dump_node(const stele_node_t *d, stele_sbuf_t *sb, const char *prefix)
{
    const stele_node_t **kids = malloc((d->nchildren + 1) * sizeof *kids);
    size_t n = 0;

    if (!kids)
        return;
    for (const stele_node_t *c = d->first_child; c && n < d->nchildren; c = c->next)
        kids[n++] = c;
    qsort(kids, n, sizeof *kids, by_name);
    for (size_t i = 0; i < n; i++) {
        const stele_node_t *c = kids[i];
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", prefix, c->name);
        if (c->is_dir) {
            stele_sbuf_append(sb, path, strlen(path));
            stele_sbuf_append(sb, "/\n", 2);
            dump_node(c, sb, path);
        } else {
            size_t need = stele_render_full(c, NULL, 0);
            char *b = malloc(need + 1);
            if (!b)
                break;
            stele_render_full(c, b, need);
            stele_sbuf_append(sb, path, strlen(path));
            stele_sbuf_putc(sb, '\n');
            stele_sbuf_append(sb, b, need);
            free(b);
        }
    }
    free(kids);
}

static char *dump(stele_tree_t *t, size_t *len)
{
    stele_sbuf_t sb;
    char *out;

    stele_sbuf_init(&sb);
    dump_node(t->root, &sb, "");
    stele_sbuf_putc(&sb, '\0');
    out = sb.p;
    *len = sb.len;
    return out;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    unsigned mode;
    int rescue;
    ffs_t *f;
    uint8_t *img = NULL;
    size_t n;
    char *text = NULL;
    int rc;

    if (size < 1 || size > (1u << 20))
        return 0;
    if (!base_fs)
        base_init();
    mode = data[0];
    rescue = (mode & M_RESCUE) != 0;
    data++;
    size--;

    if ((mode & 3) == 3) {
        size_t sl = size >= 2 ? (size_t)(data[0] | (data[1] << 8)) : 0;
        uint8_t *snap, *jr;
        uint64_t gen = 1, last = 0;
        uint32_t no, nd;

        if (size >= 2) {
            data += 2;
            size -= 2;
        }
        if (sl > size)
            sl = size;
        snap = malloc(sl + 1);
        jr = malloc(STELE_JHDR_SIZE + size - sl + 1);
        if (!snap || !jr) {
            free(snap);
            free(jr);
            return 0;
        }
        memcpy(snap, data, sl);
        rep_snapshot(snap, sl, mode);
        if (sl >= STELE_SHDR_SIZE && stele_shdr_decode(snap, &gen, &last, &no, &nd) != 0) {
            gen = 1;
            last = 0;
        }
        stele_jhdr_encode(jr, gen, last);
        memcpy(jr + STELE_JHDR_SIZE, data + sl, size - sl);
        n = STELE_JHDR_SIZE + size - sl;
        rep_journal(jr, n, mode);
        f = ffs_new();
        ffs_mkdirs(f, PT_DIR);
        put(f, "snapshot", snap, sl);
        put(f, "journal", jr, n);
        free(snap);
        free(jr);
    } else if ((mode & 3) == 2) {
        uint8_t *bj = NULL, *jr;
        size_t bn = 0;

        f = ffs_clone(base_fs, FFS_KILL, 0);
        REQUIRE(f);
        REQUIRE(ffs_get(f, PT_DIR "/journal", &bj, &bn) == 0 && bn >= STELE_JHDR_SIZE);
        jr = malloc(STELE_JHDR_SIZE + size + 1);
        if (!jr) {
            free(bj);
            ffs_free(f);
            return 0;
        }
        memcpy(jr, bj, STELE_JHDR_SIZE);
        memcpy(jr + STELE_JHDR_SIZE, data, size);
        n = STELE_JHDR_SIZE + size;
        rep_journal(jr, n, mode);
        put(f, "journal", jr, n);
        free(jr);
        free(bj);
    } else {
        img = malloc(size + 1);
        if (!img)
            return 0;
        memcpy(img, data, size);
        if ((mode & 3) == 1)
            rep_snapshot(img, size, mode);
        else
            rep_journal(img, size, mode);
        f = ffs_new();
        ffs_mkdirs(f, PT_DIR);
        put(f, (mode & 3) == 1 ? "snapshot" : "journal", img, size);
        free(img);
    }

    rc = recover(f, rescue, &text);
    if ((mode & M_TWICE) && rc == 0 && text) {
        /* the first recovery trims or sets aside what it could not use;
         * recovering what is left must give the same tree */
        char *again = NULL;
        REQUIRE(recover(f, rescue, &again) == 0 && again);
        if (strcmp(text, again) != 0)
            fprintf(stderr, "first recovery:\n%s\nsecond recovery:\n%s\n", text, again);
        REQUIRE(strcmp(text, again) == 0);
        free(again);
    }
    free(text);
    ffs_free(f);
    return 0;
}
