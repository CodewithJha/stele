/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-012: the seeds and regression inputs of fuzz_opts, run under the
 * test build (and under ASan and UBSan in make asan). */
#define LLVMFuzzerTestOneInput fz_entry
#include "../fuzz/fuzz_opts.c"

#include "../tap.h"
#include "../fuzz/fz_inputs.h"

int main(void)
{
    TAP_START("test_fz_opts");
    fz_check_target("T-FZ-012", "opts", fz_entry);
    return tap_finish();
}
