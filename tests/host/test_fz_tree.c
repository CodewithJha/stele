/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-013: the seeds and regression inputs of fuzz_tree, run under the
 * test build (and under ASan and UBSan in make asan). */
#define LLVMFuzzerTestOneInput fz_entry
#include "../fuzz/fuzz_tree.c"

#include "../tap.h"
#include "../fuzz/fz_inputs.h"

int main(void)
{
    TAP_START("test_fz_tree");
    fz_check_target("T-FZ-013", "tree", fz_entry);
    return tap_finish();
}
