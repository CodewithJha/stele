/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-015: the seeds and regression inputs of fuzz_replay, run under the
 * test build (and under ASan and UBSan in make asan). */
#define LLVMFuzzerTestOneInput fz_entry
#include "../fuzz/fuzz_replay.c"

#include "../tap.h"
#include "../fuzz/fz_inputs.h"

int main(void)
{
    TAP_START("test_fz_replay");
    fz_check_target("T-FZ-015", "replay", fz_entry);
    return tap_finish();
}
