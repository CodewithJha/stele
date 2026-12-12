/* SPDX-License-Identifier: Apache-2.0 */
/* torture: the writer and verifier of TESTING.md section 6.2 (T-PC-010,
 * T-PC-020, T-PC-021). The writer keeps 64 objects under MNT and, for each in
 * turn, writes "seq:n:<K>" and "sum::<crc32 of name:K>" in one write(), K
 * counting on from the seq the object already has. After each acknowledged
 * write it prints "ACK <name> <K>". The verifier reads every object and checks
 * the sum against the seq (integrity) and the seq against the highest ACK in
 * the ACK log (no acknowledged write lost). The ACK log is the oracle; nothing
 * is trusted from steled's own output. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "stele/journal.h"

#define NOBJ 64

static unsigned long sum_of(const char *name, long seq)
{
    char b[32];
    int n = snprintf(b, sizeof b, "%s:%ld", name, seq);

    return (unsigned long)stele_crc32(b, (size_t)n);
}

static void obj_path(char *out, size_t cap, const char *mnt, int i)
{
    snprintf(out, cap, "%s/o%02d", mnt, i);
}

static long read_seq(int fd, unsigned long *sum)
{
    char b[4096];
    long r = read(fd, b, sizeof b - 1);
    long seq = 0;

    *sum = 0;
    if (r <= 0)
        return 0;
    b[r] = 0;
    char *s = strstr(b, "seq:n:");
    char *u = strstr(b, "sum::");
    if (s)
        seq = atol(s + 6);
    if (u)
        *sum = strtoul(u + 5, NULL, 10);
    return seq;
}

static int writer(const char *mnt)
{
    int fd[NOBJ];
    long seq[NOBJ];
    char path[4096], payload[128];

    for (int i = 0; i < NOBJ; i++) {
        unsigned long sum;

        obj_path(path, sizeof path, mnt, i);
        fd[i] = open(path, O_RDWR | O_CREAT, 0666);
        if (fd[i] < 0) {
            printf("ERR o%02d 0 open %d\n", i, errno);
            fflush(stdout);
            return 2;
        }
        seq[i] = read_seq(fd[i], &sum);
        printf("AT o%02d %ld\n", i, seq[i]);
    }
    fflush(stdout);
    /* Resume where the previous writer stopped: the first object that is behind
     * object 0. This keeps the whole write history one round-robin sequence. */
    int start = 0;

    while (start < NOBJ && seq[start] >= seq[0])
        start++;
    if (start == NOBJ)
        start = 0;
    for (;;) {
        for (int j = 0; j < NOBJ; j++) {
            int i = (start + j) % NOBJ;
            char name[8];
            long k = ++seq[i];
            int n;

            snprintf(name, sizeof name, "o%02d", i);
            n = snprintf(payload, sizeof payload, "seq:n:%ld\nsum::%lu\n", k, sum_of(name, k));
            errno = 0;
            if (write(fd[i], payload, (size_t)n) != n) {
                printf("ERR o%02d %ld %d\n", i, k, errno);
                fflush(stdout);
                return 3;
            }
            printf("ACK o%02d %ld\n", i, k);
            fflush(stdout);
        }
    }
}

static int verifier(const char *mnt, const char *ackfile)
{
    long ack[NOBJ];
    char line[256], path[4096];
    FILE *f;
    long seqs[NOBJ];
    int present = 0, bad = 0, back = 0, absent = 0, nonprefix = 0;

    memset(ack, 0, sizeof ack);
    f = !strcmp(ackfile, "-") ? stdin : fopen(ackfile, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            int idx;
            long k;

            if (sscanf(line, "ACK o%d %ld", &idx, &k) == 2 && idx >= 0 && idx < NOBJ)
                if (k > ack[idx])
                    ack[idx] = k;
        }
        if (f != stdin)
            fclose(f);
    }
    memset(seqs, 0, sizeof seqs);
    for (int i = 0; i < NOBJ; i++) {
        unsigned long sum;
        long seq;
        int fd;

        obj_path(path, sizeof path, mnt, i);
        fd = open(path, O_RDONLY);
        if (fd < 0) {
            absent++;
            if (ack[i] > 0) {
                bad++;
                printf("o%02d missing, ack %ld sum BAD\n", i, ack[i]);
            } else {
                printf("o%02d absent (no ACKs)\n", i);
            }
            continue;
        }
        seq = read_seq(fd, &sum);
        close(fd);
        seqs[i] = seq;
        present++;
        char name[8];
        int ok, behind;

        snprintf(name, sizeof name, "o%02d", i);
        ok = (seq > 0 || ack[i] == 0) && sum == sum_of(name, seq);
        behind = seq < ack[i];

        if (!ok)
            bad++;
        if (behind)
            back++;
        printf("o%02d %ld sum %s%s%s\n", i, seq, ok ? "ok" : "BAD",
               behind ? " BACK" : "", ack[i] ? "" : " (no ACKs)");
    }
    /* The writer goes round the objects in order, so any recovered prefix of its
     * writes has seq[0] >= seq[1] >= ... >= seq[63] >= seq[0] - 1. */
    for (int i = 1; i < NOBJ; i++)
        if (seqs[i] > seqs[i - 1])
            nonprefix++;
    if (seqs[0] - seqs[NOBJ - 1] > 1)
        nonprefix++;
    if (nonprefix)
        printf("NONPREFIX: recovered seqs are not a prefix of the write order\n");
    printf("verify: objects=%d present=%d absent=%d bad=%d back=%d nonprefix=%d\n", NOBJ,
           present, absent, bad, back, nonprefix);
    return (bad || back || nonprefix) ? 1 : 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc >= 3 && !strcmp(argv[1], "write"))
        return writer(argv[2]);
    if (argc >= 4 && !strcmp(argv[1], "verify"))
        return verifier(argv[2], argv[3]);
    fprintf(stderr, "usage: torture write MNT | torture verify MNT ACKLOG|-\n");
    return 2;
}
