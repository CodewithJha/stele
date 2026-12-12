/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-018: the seeds and regression inputs of fuzz_bridge_json, run under the
 * test build (and under ASan and UBSan in make asan). */
#define LLVMFuzzerTestOneInput fz_entry
#include "../fuzz/fuzz_bridge_json.c"

#include "../tap.h"
#include "../fuzz/fz_inputs.h"

int main(void)
{
    TAP_START("test_fz_bridge_json");
    fz_check_target("T-FZ-018", "bridge_json", fz_entry);
    return tap_finish();
}
