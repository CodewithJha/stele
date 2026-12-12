/* SPDX-License-Identifier: Apache-2.0 */
/* Runs a fuzz entry point over the committed seed corpus and regression
 * inputs of one target, from an ordinary test program (so that make test and
 * make asan cover them without libFuzzer). Include after the harness source
 * and tap.h. The test is run from the repository root. */
#ifndef STELE_FZ_INPUTS_H
#define STELE_FZ_INPUTS_H

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int (*fz_entry_fn)(const uint8_t *, size_t);

/* Returns the number of files run, or -1 when the directory is absent. */
static int fz_run_dir(const char *dir, fz_entry_fn fn)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;

    if (!d)
        return -1;
    while ((e = readdir(d)) != NULL) {
        char path[600];
        FILE *f;
        long len;
        uint8_t *buf;

        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        f = fopen(path, "rb");
        if (!f)
            continue;
        fseek(f, 0, SEEK_END);
        len = ftell(f);
        fseek(f, 0, SEEK_SET);
        buf = malloc((size_t)len + 1);
        if (buf && fread(buf, 1, (size_t)len, f) == (size_t)len) {
            fn(buf, (size_t)len);
            n++;
        }
        free(buf);
        fclose(f);
    }
    closedir(d);
    return n;
}

/* One TAP test: every file of tests/fuzz/corpus/<name> and tests/fuzz/regress/<name>. */
static void fz_check_target(const char *id, const char *name, fz_entry_fn fn)
{
    char dir[200];
    int seeds, regress;

    T_BEGIN(id, "fuzz target runs its seeds and regression inputs without a finding");
    snprintf(tap_name + strlen(tap_name), sizeof tap_name - strlen(tap_name), " (fuzz_%s)", name);
    snprintf(dir, sizeof dir, "tests/fuzz/corpus/%s", name);
    seeds = fz_run_dir(dir, fn);
    snprintf(dir, sizeof dir, "tests/fuzz/regress/%s", name);
    regress = fz_run_dir(dir, fn);
    CHECK(seeds > 0);
    T_DIAG("fuzz_%s: %d seed files, %d regression files", name, seeds, regress < 0 ? 0 : regress);
    T_END();
}

#endif
