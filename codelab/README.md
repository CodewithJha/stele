# Codelab

**Status: draft. Host and target steps run on 2026-12-07; the QPP step is not implemented.**

[stele-codelab.md](stele-codelab.md) follows the step structure of [docs/CODELAB-OUTLINE.md](../docs/notes/CODELAB-OUTLINE.md). It is plain Markdown so it can be converted to the format of `qnx/codelabs` later (that format has not been checked).

## What is real

- Steps marked **HOST** use only commands that work on a Linux host: `make host sim test`, `stele-sim`, `stele-replay -n`, `stele-bridge -n`, `stele-inspect` with `feed.py`, and `grep`. Their outputs were captured in a real run: [../docs/evidence/codelab/host-steps.log](../docs/evidence/codelab/host-steps.log). Re-create it with `sh docs/evidence/codelab/host-steps.sh` from the repository root after `make host sim`. The simulator stands in for `steled` there. It is not QNX.
- Steps marked **TARGET** ran on QNX SDP 8.0 under QEMU (software emulation, no KVM). Their raw output is in `../docs/evidence/codelab/step1-boot.log` to `step8-inbound.log`. Re-create it with `docs/evidence/codelab/target-steps.sh` (needs a stock guest on port 2223 and a `qnx/build-image.sh` guest on port 2222; the header of the script says how).
- The MQTT broker in steps 7 and 8 is `tests/support/minibroker.py`, a small test broker. It is not Mosquitto.

## What is not run

- Step 9 (QPP mirror): not implemented, not run.

## Checklist

- [x] Step 1: boot a QEMU image, `uname -a` (`step1-boot.log`)
- [x] Step 2: `ls /pps` on a stock image, and the unmodified app failing (`step2-fail.log`)
- [x] Step 3: `make qnx` and `scp` (`step3-build.log`)
- [x] Step 4: start `steled` non-root, `ls /pps`, `pidin` (`step4-steled.log`)
- [x] Step 5: HVAC trio running unchanged (`step5-hvac.log`)
- [x] Step 6: `SIGKILL`, restart, value still present (`step6-crash.log`)
- [x] Step 7: bridge to a broker (test broker, not Mosquitto) (`step7-mqtt.log`)
- [x] Step 8: inbound write (`step8-inbound.log`)
- [ ] Step 9: QPP mirror (not implemented)
- [ ] Run steps 7 and 8 against a real Mosquitto
- [ ] Check the format rules of `qnx/codelabs` before opening a pull request
