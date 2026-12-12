# Codelab

**Status: published in claat format, including the QPP step.**

**Status of the runs: HOST steps run on 2026-12-11 and 2026-12-12; TARGET steps (1 to 9) re-run together on fresh QNX 8.0 guests on 2026-12-12.**

## Formats

- [stele-pps-on-qnx8/stele-pps-on-qnx8.md](stele-pps-on-qnx8/stele-pps-on-qnx8.md) is the codelab in the official QNX format ([qnx/codelabs](https://github.com/qnx/codelabs), guide: <https://qnx.github.io/codelabs/codelab-to-create-codelab/>). It is Markdown for claat, Google's codelab tool, in the QNX fork ([qnx/tools](https://github.com/qnx/tools), directory `claat`). It has a metadata block, one `##` heading and a `Duration:` line per step, and `Positive` and `Negative` info boxes. Its images are in `stele-pps-on-qnx8/img/`.
- [stele-codelab.md](stele-codelab.md) is the earlier plain-Markdown draft. It is kept so that the old link keeps working and so that GitHub shows it without a build. It follows the step structure of [docs/CODELAB-OUTLINE.md](../docs/notes/CODELAB-OUTLINE.md). The claat version is the maintained one.

## Build and preview

You need git and Go. `build.sh` builds the QNX fork of claat if `claat` is not on your `PATH` (it clones `qnx/tools` next to the repository, or into `$CLAAT_SRC`), then exports the HTML. It can be run again safely.

```sh
sh codelab/build.sh
cd codelab/build-html/stele-pps-on-qnx8 && claat serve    # preview in a browser
```

The same export as one command: `claat export -f html -o codelab/build-html codelab/stele-pps-on-qnx8/stele-pps-on-qnx8.md`. The output in `codelab/build-html/` is generated and is ignored by git. CI runs `build.sh` on every push and pull request (job `codelab`).

The claat `id` in the metadata block must equal the file name without `.md`.

## What is real

- Steps marked **HOST** use only commands that work on a Linux host: `make host sim test`, `stele-sim`, `stele-replay -n`, `stele-bridge -n`, `stele-inspect` with `feed.py`, and `grep`. Their outputs were captured in a real run: [../docs/evidence/codelab/host-steps.log](../docs/evidence/codelab/host-steps.log). Re-create it with `sh docs/evidence/codelab/host-steps.sh` from the repository root after `make host sim`. The simulator stands in for `steled` there. It is not QNX.
- Steps marked **TARGET** ran on QNX SDP 8.0 under QEMU (software emulation, no KVM). Their raw output is in `../docs/evidence/codelab/step1-boot.log` to `step9-qpp-tests.log`. Re-create it with `docs/evidence/codelab/target-steps.sh` (needs a stock guest on port 2223, a `qnx/build-image.sh` guest on port 2222 and QPP built from its own repository; the header of the script says how). The script also runs `stele-scan` on the host (`step10-scan.log`).
- The MQTT broker in steps 7 and 8 is `tests/support/minibroker.py`, a small test broker. It is not Mosquitto.

## What is not run

- Rewriting an app for QPP: not done. Only the one-way mirror ran.
- Steps 7 and 8 against a real Mosquitto: not run.

## Checklist

- [x] Step 1: boot a QEMU image, `uname -a` (`step1-boot.log`)
- [x] Step 2: `ls /pps` on a stock image, and the unmodified app failing (`step2-fail.log`)
- [x] Step 3: `make qnx` and `scp` (`step3-build.log`)
- [x] Step 4: start `steled` non-root, `ls /pps`, `pidin` (`step4-steled.log`)
- [x] Step 5: HVAC demo trio (our own apps) running (`step5-hvac.log`)
- [x] Step 6: `SIGKILL`, restart, value still present (`step6-crash.log`)
- [x] Step 7: bridge to a broker (test broker, not Mosquitto) (`step7-mqtt.log`)
- [x] Step 8: inbound write (`step8-inbound.log`)
- [x] Step 9: QPP mirror against a real QPP (`step9-qpp.log`, `step9-qpp-tests.log`)
- [x] Step 10: `stele-scan` on the sample file, host only (`step10-scan.log`)
- [ ] Run steps 7 and 8 against a real Mosquitto
- [x] Check the format rules of `qnx/codelabs` (done: the claat export succeeds)
- [ ] Open the pull request to `qnx/codelabs` (not done)
