/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-017: the seeds and regression inputs of fuzz_bridge_config, run under the
 * test build (and under ASan and UBSan in make asan). */
#define LLVMFuzzerTestOneInput fz_entry
#include "../fuzz/fuzz_bridge_config.c"

#include "../tap.h"
#include "../fuzz/fz_inputs.h"

int main(void)
{
    TAP_START("test_fz_bridge_config");
    fz_check_target("T-FZ-017", "bridge_config", fz_entry);
    return tap_finish();
}
