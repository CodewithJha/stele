/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-021: the seeds and regression inputs of fuzz_pps, run under the
 * test build (and under ASan and UBSan in make asan). */
#define LLVMFuzzerTestOneInput fz_entry
#include "../fuzz/fuzz_pps.c"

#include "../tap.h"
#include "../fuzz/fz_inputs.h"

int main(void)
{
    TAP_START("test_fz_pps");
    fz_check_target("T-FZ-021", "pps", fz_entry);
    return tap_finish();
}
