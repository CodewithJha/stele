/* SPDX-License-Identifier: Apache-2.0 */
/* Tiny TAP harness for Stele tests. No external framework.
 *
 *   T_BEGIN("T-UNIT-001", "description");
 *   CHECK(cond);  CHECK_EQ(a, b);  CHECK_STR(a, b);
 *   T_END();
 *
 * Every CHECK failure marks the current test failed and prints a diagnostic.
 * T_SKIP records an intentionally deferred test with a reason.
 */
#ifndef STELE_TAP_H
#define STELE_TAP_H

#include <stdio.h>
#include <string.h>

static int tap_n, tap_pass, tap_fail, tap_skip, tap_cur_failed;
static char tap_name[256];

#define T_BEGIN(id, desc)                                                    \
    do {                                                                     \
        snprintf(tap_name, sizeof tap_name, "%s %s", (id), (desc));          \
        tap_cur_failed = 0;                                                  \
    } while (0)

#define T_END()                                                              \
    do {                                                                     \
        tap_n++;                                                             \
        if (tap_cur_failed) {                                                \
            tap_fail++;                                                      \
            printf("not ok %d - %s\n", tap_n, tap_name);                     \
        } else {                                                             \
            tap_pass++;                                                      \
            printf("ok %d - %s\n", tap_n, tap_name);                         \
        }                                                                    \
        fflush(stdout);                                                      \
    } while (0)

#define T_SKIP(id, desc, reason)                                             \
    do {                                                                     \
        tap_n++;                                                             \
        tap_skip++;                                                          \
        printf("ok %d - %s %s # SKIP %s\n", tap_n, (id), (desc), (reason));  \
    } while (0)

#define T_DIAG(...)                                                          \
    do {                                                                     \
        printf("# ");                                                        \
        printf(__VA_ARGS__);                                                 \
        printf("\n");                                                        \
        fflush(stdout);                                                      \
    } while (0)

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            tap_cur_failed = 1;                                              \
            printf("# %s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                    \
    } while (0)

#define CHECK_EQ(a, b)                                                       \
    do {                                                                     \
        long long tap_a = (long long)(a), tap_b = (long long)(b);            \
        if (tap_a != tap_b) {                                                \
            tap_cur_failed = 1;                                              \
            printf("# %s:%d: %s == %s failed (%lld vs %lld)\n", __FILE__,    \
                   __LINE__, #a, #b, tap_a, tap_b);                          \
        }                                                                    \
    } while (0)

#define CHECK_STR(a, b)                                                      \
    do {                                                                     \
        const char *tap_sa = (a), *tap_sb = (b);                             \
        if (!tap_sa || !tap_sb || strcmp(tap_sa, tap_sb) != 0) {             \
            tap_cur_failed = 1;                                              \
            printf("# %s:%d: %s == %s failed ('%s' vs '%s')\n", __FILE__,    \
                   __LINE__, #a, #b, tap_sa ? tap_sa : "(null)",             \
                   tap_sb ? tap_sb : "(null)");                              \
        }                                                                    \
    } while (0)

#define CHECK_MEM(a, b, n)                                                   \
    do {                                                                     \
        if (memcmp((a), (b), (n)) != 0) {                                    \
            tap_cur_failed = 1;                                              \
            printf("# %s:%d: memcmp(%s, %s, %s) failed\n", __FILE__,         \
                   __LINE__, #a, #b, #n);                                    \
        }                                                                    \
    } while (0)

#define TAP_START(name)                                                      \
    do {                                                                     \
        printf("TAP version 13\n# suite: %s\n", (name));                    \
    } while (0)

/* Prints the plan and a count line; evaluates to the process exit status. */
static inline int tap_finish(void)
{
    printf("1..%d\n", tap_n);
    printf("# tests %d pass %d fail %d skip %d\n", tap_n, tap_pass, tap_fail,
           tap_skip);
    return tap_fail ? 1 : 0;
}

#endif
