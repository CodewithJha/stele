# Codelab

**Status: draft. Host steps run, target steps pending.**

[stele-codelab.md](stele-codelab.md) follows the step structure of [docs/CODELAB-OUTLINE.md](../docs/CODELAB-OUTLINE.md). It is plain Markdown so it can be converted to the format of `qnx/codelabs` later (that format has not been checked).

## What is real

- Steps marked **HOST** use only commands that work today: `make host sim test`, `stele-sim`, `stele-replay -n`, `stele-bridge -n`, `stele-inspect` with `feed.py`, and `grep`. Their outputs were captured in a real run on a Linux host: [../docs/evidence/codelab/host-steps.log](../docs/evidence/codelab/host-steps.log). Re-create it with `sh docs/evidence/codelab/host-steps.sh` from the repository root after `make host sim`.
- The simulator stands in for `steled`. It is not QNX.

## What is not run

Every step marked **TARGET STEPS (pending, not yet run)** contains intended commands only. No output is shown for them.

## Checklist: to run on the QNX 8.0 target

Each item writes its real output to the file named. Tick it only when the file exists.

- [ ] Step 1: boot a QEMU image, `uname -a` (`docs/evidence/codelab/step1-boot.log`)
- [ ] Step 2: `ls /pps` on a stock image, and the unmodified app failing (`step2-fail.log`)
- [ ] Step 3: `make qnx ARCH=x86_64` and `scp` (`step3-build.log`); needs the `qnx` make target, which does not exist yet
- [ ] Step 4: start `steled` non-root, `ls /pps`, `pidin` (`step4-steled.log`); needs `steled`
- [ ] Step 5: HVAC trio running unchanged (`step5-hvac.log`); needs `demo/hvac/`
- [ ] Step 6: `kill -9`, restart, value still present (`step6-crash.log`); needs `qnx/stele-start.sh`
- [ ] Step 7: bridge to a real Mosquitto, `mosquitto_sub` (`step7-mqtt.log`); needs Mosquitto and `qnx/bridge.conf`
- [ ] Step 8: inbound `mosquitto_pub` (`step8-inbound.log`)
- [ ] Step 9: QPP mirror, or remove the step (`step9-qpp.log`)
- [ ] Re-read every command and fix paths and options against SDP 8.0
- [ ] Check the format rules of `qnx/codelabs` before opening a pull request
