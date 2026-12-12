/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-011: the seeds and regression inputs of fuzz_attr, run under the
 * test build (and under ASan and UBSan in make asan). */
#define LLVMFuzzerTestOneInput fz_entry
#include "../fuzz/fuzz_attr.c"

#include "../tap.h"
#include "../fuzz/fz_inputs.h"

int main(void)
{
    TAP_START("test_fz_attr");
    fz_check_target("T-FZ-011", "attr", fz_entry);
    return tap_finish();
}
