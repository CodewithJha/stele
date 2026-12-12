# Stele roadmap

Status: **In progress; host work and the Day 2 QNX work are done (2026-12-07).** All dates and times are IST (UTC+5:30). Gates G0 and G1 are met and the G2 core tests pass on a QNX 8.0 x86_64 guest under QEMU (TCG): 40 of 40 target conformance tests and 9 of 9 persistence checks ([evidence](evidence/README.md)). All target conformance tests are written (84 of 84 pass in the final run, Phase H, D-72, D-93). Torture ran on QNX in reduced form (D-74): T-PC-010 334 cycles, T-PC-020 34 and T-PC-021 33 QEMU kills, 0 corrupt objects; the UDP event stream reached the host inspector (D-76). Day 4 (2026-12-07): the `secpol` policy compiles and runs in a rebuilt image (D-77), a baked image exists (`qnx/build-image.sh`, D-88), T-LIM, T-SEC, T-RPL and T-BRG-001 to 008 ran on the target, and the codelab target steps ran. Phase H (2026-12-07) closed D-84, D-85, D-87 and `?opens` (D-90 to D-93): the final 84-line conformance run has 84 pass, 0 fail, 0 skipped. Not done: the full 500 and 200 cycle counts, a real power cut, the fuzz campaign, the priority demo and soak, the QPP mirror, a run against real Mosquitto, a comparison against a real 7.1 PPS or an unchanged 7.1 application (the pre-8.0 public-source usage scan is done, D-111). The schedule below is the original plan.

Key dates:

| Date (IST) | Event |
|---|---|
| Mon Dec 7, 2026 | Day 1: portable core on the host |
| Tue Dec 8 | Day 2: QNX resource-manager layer and QEMU; go/no-go at 12:00 |
| Wed Dec 9 | Day 3: bridges, inspector, replay |
| Thu Dec 10 | Day 4: hardening, power-cut torture, security policy, docs |
| Fri Dec 11 | Video |
| Sat Dec 12 | Devpost text, codelab PR, second novelty search |
| Sun Dec 13 | Clean-clone dry run |
| Mon Dec 14 | **Submit by the evening (target 18:00)** |
| Tue Dec 15 | Spare |
| Wed Dec 16, 00:30 | Official submission deadline (Dec 15, 2:00 PM US Eastern) |

Contents

1. [Overview](#1-overview)
2. [Build days](#2-build-days)
3. [Buffer days](#3-buffer-days)
4. [Gates](#4-gates)
5. [Submission checklist](#5-submission-checklist)
6. [Descope order](#6-descope-order)
7. [After the hackathon](#7-after-the-hackathon)

## 1. Overview

```mermaid
gantt
  title Stele plan to submission (IST)
  dateFormat YYYY-MM-DD
  axisFormat %d %b
  section Build days
  Day 1 portable core on host            :d1, 2026-12-07, 1d
  Day 2 QNX resmgr layer and QEMU        :d2, 2026-12-08, 1d
  Day 3 bridges and inspector and replay :d3, 2026-12-09, 1d
  Day 4 hardening and torture and docs   :d4, 2026-12-10, 1d
  section Background runs
  Fuzz campaign (host part done 2026-12-08)  :fz, 2026-12-10, 1d
  Overnight soak                         :sk, 2026-12-10, 1d
  section Buffer and submission
  Video                                  :v1, 2026-12-11, 1d
  Devpost text and codelab PR            :t1, 2026-12-12, 1d
  Clean-clone dry run                    :c1, 2026-12-13, 1d
  Submit by evening                      :s1, 2026-12-14, 1d
  Spare                                  :sp, 2026-12-15, 1d
  section Gates
  Go or no-go at noon                    :milestone, g1, 2026-12-08, 0d
  Deadline at 0030 IST                   :milestone, g2, 2026-12-16, 0d
```

The order is deliberate. Day 1 needs no QNX at all, so it is productive even while the SDP licence and installation are still in progress. Day 2 is the first day that depends on QNX. Days 3 and 4 add the product around the core and the evidence that it is robust. Dec 11 to 13 are buffer, because QNX setup is the most likely thing to slip.

## 2. Build days

Each build day is planned as 12 working hours, hour 0 to hour 12, starting at 09:00 IST (so hour 6 is 15:00). Each day ends with exit criteria. If a day's exit criteria are not met, the next day starts by meeting them, and the descope order in §6 is applied.

### Day 1, Mon Dec 7: portable core on the host

| Hours | IST | Work | Output |
|---|---|---|---|
| 0 to 2 | 09:00 to 11:00 | Start the SDP prerequisites first, because they wait on others: myQNX account, QNX Everywhere licence request, QNX Software Center download. Meanwhile: repository skeleton, `Makefile` with `host`, `test`, `asan`, `fuzz` targets, unit-test harness | build skeleton; licence request submitted |
| 2 to 6 | 11:00 to 15:00 | `attr.c` (line parser, renderer, qualifiers) and `tree.c` (objects, directories, merge, delete, truncate, item sets, limits) | T-UNIT-001 to T-UNIT-006 pass |
| 6 to 9 | 15:00 to 18:00 | `delta.c` (per-OCB queues, reflect rule, backlog and purge, render to buffer) and `opts.c` (open options, filters) | T-UNIT-007 to T-UNIT-011 pass |
| 9 to 12 | 18:00 to 21:00 | `journal.c`: record and snapshot formats, CRC32, recovery, compaction, fault-injection table; host truncation harness. When the SDP is installed: run the Day 1 checks from [BUILDING.md](BUILDING.md) §10, build a `qcc` hello world, boot a stock `mkqnximage` QEMU image | T-UNIT-012, T-PER host tests, T-PC-001 running; Day 1 evidence logs |

Exit criteria: `make host test asan` green; T-PC-001 passes on a 1 000-record journal; the result of the "is there a `pps` binary in 8.0" check is recorded; gate G0 (§4) status known.

**Day 1 status (2026-12-07):** host part done. `make host test asan` was green at the end of Day 1 with 39 tests (37 pass, 2 target-only skips); after the host work listed in the progress note below a fresh run (2026-12-07, after the host work below, including the Python tests) is 182 tests (179 pass, 0 fail, 3 skips: T-PER-017, T-PER-018, T-BRG-032) in `make host test asan` with gcc, and `make CC=clang host test` is green. T-PC-001 passes on a 1 000-record journal (offsets 40 to end checked against an independent model). The SDP part of Day 1 was done later the same day: the SDP checks of BUILDING.md §10, the `pps` binary check (SDP 8.0 has no `pps` binary, `libpps` or `pps.h`), the `qcc` hello world and the stock QEMU boot all ran, so G0 is met ([day1/sdp-check.log](evidence/day1/sdp-check.log), [day2/boot.log](evidence/day2/boot.log)). See [DECISIONS.md](DECISIONS.md).

### Day 2, Tue Dec 8: QNX resource-manager layer and QEMU

| Hours | IST | Work | Output |
|---|---|---|---|
| 0 to 2 | 09:00 to 11:00 | Finish G0 if needed. Cross-build the core with `qcc`; a minimal resource manager attached at `/pps` in QEMU | `ls /pps` works in the guest |
| 2 to 6 | 11:00 to 15:00 | `resmgr.c`: open with options, read, write, readdir, `mkdir`, `unlink`, `stat`, `ftruncate`; extended OCB; deferred replies for `?wait`; unblock handling | `echo` and `cat` work; `cat "...?wait,delta"` updates live |
| 6 to 8 | 15:00 to 17:00 | `notify.c`: `io_notify` for `ionotify()` and `poll()`; `.all`, `?deltadir`, `.notify`, `?opens` wired to the core | T-ION and T-ALL tests runnable |
| 8 to 10 | 17:00 to 19:00 | `main.c`: options, thread pool, persist thread, signal thread, event emitter (`hello`, `obj`, `w`, `cr`, `rm`, `tr`, `open`, `close`, `wt`, `wk`, `sync`, `j`); `procmgr_ability()` and `-U`; `qnx/stele-start.sh` restart loop | `steled` runs as uid 450; events reach the host |
| 10 to 12 | 19:00 to 21:00 | Conformance suite v1 on QEMU; first evidence logs (boot, `ls /pps`, `echo`/`cat`, `?wait`, `pidin` showing non-root); update the README evidence map | logs in `docs/evidence/day2/` |

Exit criteria (met 2026-12-07; `?opens`/`_opens` were left out then and came in with D-93): T-OBJ, T-WR, T-RD and T-WAIT tests pass on QEMU x86_64; `steled` is non-root; persistence survives an orderly restart and a `kill -9` (manual check); evidence committed.

### Day 3, Wed Dec 9: bridges, inspector, replay

Progress note (2026-12-07, done early on the host): the `stele-bridge` MQTT work in the first row below is built and tested against a fake broker (T-BRG-001 to T-BRG-011). Also done early on the host: the event serialiser of INSPECTOR-UI section 3 with UDP, file and stdout sinks (T-INS-001, T-INS-002, T-INS-020 to 023), the `stele-replay` host parts of row 6 (record, replay, journal conversion; T-RPL-001 to 005 host variants, T-RPL-006, T-RPL-020, T-INS-010) and, in place of the demo apps of row 3, the `stele-sim` host simulator with the HVAC trio, media player and flood/gauge scenarios (T-SIM-001 to 005) plus a committed sample recording. Not done: the check against a real Mosquitto, every QNX run, the QPP mirror, which stays a stretch item, and any run of the inspector against a real target. The `stele-inspect` web UI of rows 4 to 10 is built on the host: server, Board and drawer, Stream, Persistence, Subscribers, Bridges, Replay, Settings, light theme, screenshots in docs/evidence/ui/. Serial input and the 2 000 events per second rendering budget are not done.

| Hours | IST | Work | Output |
|---|---|---|---|
| 0 to 3 | 09:00 to 12:00 | `stele-bridge` MQTT: packet codec with unit tests (T-BRG-011), CONNECT, PUBLISH with retain, QoS 1 window, keep alive, backoff, resync, inbound allowlist | MQTT state visible in `mosquitto_sub` |
| 3 to 4 | 12:00 to 13:00 | QPP mirror, strictly timeboxed: clone and build QPP from its own repository; if it runs, implement the mirror; if not, record why and drop it | QPP decision recorded (done 2026-12-12: QPP built and run, mirror implemented; see D-110) |
| 4 to 6 | 13:00 to 15:00 | Demo apps: HVAC trio, media player, flood and gauge | our own demo apps run against `steled` |
| 6 to 10 | 15:00 to 19:00 | `stele-inspect`: server, Board and drawer, Stream, Persistence, Subscribers, following [DESIGN.md](DESIGN.md) | live Board in the browser |
| 10 to 12 | 19:00 to 21:00 | `stele-replay` record, replay and journal conversion; Bridges screen | replay round trip works |

Exit criteria: an HVAC change made on the target appears on the Board and in `mosquitto_sub` within the same second; a recording replays; T-BRG-001 to T-BRG-008 pass.

### Day 4, Thu Dec 10: hardening, power-cut torture, security policy, docs

| Hours | IST | Work | Output |
|---|---|---|---|
| 0 to 3 | 09:00 to 12:00 | `qnx/secpol/stele.secpol`, ability check, T-SEC tests; limits suite T-LIM | non-root and ability evidence |
| 3 to 6 | 12:00 to 15:00 | Start the fuzz campaign (T-FZ, background); `kill -9` loop T-PC-010; QEMU power-cut harness T-PC-020 and T-PC-021 (background); priority demo T-PRIO-001 | first torture counts |
| 6 to 8 | 15:00 to 17:00 | Update [PPS-COMPAT.md](PPS-COMPAT.md) from the test results; fix or document every failing row; edge cases | matrix matches reality |
| 8 to 10 | 17:00 to 19:00 | Codelab draft from [CODELAB-OUTLINE.md](notes/CODELAB-OUTLINE.md) with real outputs (**partly done 2026-12-07**: [codelab/stele-codelab.md](../codelab/stele-codelab.md) has its host steps run; the target steps ran on the guest later, see the Day 4 status); first novelty re-search; final category decision | codelab draft; category chosen |
| 10 to 12 | 19:00 to 21:00 | Clean-up, README evidence map with line references, optional `aarch64le` build check; start the overnight soak T-SOAK-001 | release candidate |

**Day 4 status (2026-12-07):** done: `qnx/secpol/stele.secpol` with T-SEC tests (compiled, loaded in a `secure` image, `steled` runs as `stele_t`; the policy cannot remove the SDP's default unprivileged abilities, D-78); the T-LIM suite on the target (10 of 10), which found two `steled` bugs that are fixed (D-80, D-81); `qnx/build-image.sh`, `qnx/check-image.sh` and a boot check (D-88); `stele-replay` T-RPL-001 to 005 and `stele-bridge` T-BRG-001 to 008 on the guest (the broker is a test fixture, not Mosquitto, D-86); the codelab target steps with real output (step 9, QPP, not implemented); a full conformance run on the final guest (84 lines, 82 pass, 2 skipped; Phase H reran it with 84 pass, see below); PPS-COMPAT rows C-26, C-57 and C-58 verified. Done earlier: reduced `kill -9` and QEMU kill torture (D-74). Not done then: fuzz campaign, full-count torture, priority demo, soak, QPP mirror, any run against Mosquitto (the last one was done in Phase I1).

**Phase I2 status (2026-12-08, host only):** the fuzz campaign was run on the host: 9 libFuzzer targets (attr, opts, tree, journal, replay, mqtt, bridge_config, bridge_json, bridge_stream) under ASan and UBSan, 30 to 60 minutes each, 351 705 058 executions in total, 1 finding in a smoke run (fixed, D-101), 0 in the timed runs ([summary](evidence/fuzz/SUMMARY.md)). Still pending: runs of the planned 1 hour per target, AFL++, fuzzing of the event serialiser and of anything that needs the QNX target.

**Phase H status (2026-12-07):** done: the replay creates missing target directories (D-90, T-RPL-007); `stele-bridge -e` sends `br` and `map` events (D-91, T-BRG-033, UDP from the guest to the host); object-level export for directories with exported and inbound objects (D-92, T-BRG-034); `?opens`, `_opens` and `%@name.r,w` (D-93, T-OPT-001, T-OPT-002). Target reruns on the final build: conformance 84 of 84 ([conformance-final.tap](evidence/target/conformance-final.tap)), T-LIM 10 of 10, T-RPL 6 of 6, T-BRG 10 of 10 ([brg-final.tap](evidence/bridge/brg-final.tap)). Still not done: the items listed in D-94, except the run against Mosquitto.

**Phase I1 status (2026-12-07):** done: the bridge ran against a real broker, Mosquitto 2.0.21. Host T-BRG-032 19 of 19; guest T-BRG-001 to 008, 033 and 034 10 of 10 with a real broker stop and start for T-BRG-007 and T-BRG-008 ([brg-mosquitto-target.tap](evidence/bridge/brg-mosquitto-target.tap), D-95 to D-97). No bridge bug was found. Not done: other brokers, TLS, MQTT 5, authentication, a power-cut or network-partition test, the QPP mirror.

Exit criteria: NFR-01 to NFR-05 have numbers (or honest partial numbers); every PPS-COMPAT row has a status that matches the tests; the codelab draft is complete.

## 3. Buffer days

| Date | Work | Done when |
|---|---|---|
| Fri Dec 11 | Collect soak results. Record the video following the storyboard below in the QEMU guest and the host browser; edit with `ffmpeg`; no music, or original or royalty-free audio only; no QNX or third-party logos. Upload to YouTube as public | video under 3:00 is public on YouTube |
| Sat Dec 12 | Write the Devpost description (problem, what it does, how it uses QNX, evidence pointers, what is not done); open the codelab pull request to `qnx/codelabs`; second novelty search on Devpost and GitHub | Devpost draft saved; PR URL recorded |
| Sun Dec 13 | Clean-clone dry run following [BUILDING.md](BUILDING.md) §12; fix every problem found | dry-run log in `docs/evidence/` (the host-only part of it was done early on 2026-12-07: [evidence/day3/clean-clone-host.log](evidence/day3/clean-clone-host.log); the QNX part is pending) |
| Mon Dec 14 | Final read of the README and Devpost text; submit by the evening | submission confirmation |
| Tue Dec 15 | Spare. Only fixes to text if something is wrong; no new features | - |

Video storyboard (target 2:40, hard limit 3:00):

| Time | Scene |
|---|---|
| 0:00 to 0:15 | Title card; the discontinuation-notice line with its URL; `ls /pps` failing on a stock 8.0 guest |
| 0:15 to 0:40 | Boot the image; `steled` starts; `pidin` shows it is not root |
| 0:40 to 1:10 | `echo` and `cat ...?wait,delta` in two terminals; the unchanged HVAC app runs |
| 1:10 to 1:40 | Inspector Board live; flood publisher at low priority while the high-priority gauge keeps updating, with Stele's own counters visible |
| 1:40 to 2:10 | `kill -9 steled` mid-write, restart, state intact; then the torture counts ("N power-cut cycles, 0 corrupt objects") |
| 2:10 to 2:35 | The same objects in `mosquitto_sub` (and QPP, which landed; see docs/evidence/qpp/): "migrate on your schedule" |
| 2:35 to 2:50 | Repository map: `src/resmgr.c`, `qnx/secpol/stele.secpol`, `qnx/image.build`, evidence folder, codelab link, licence |

## 4. Gates

| Gate | When | Condition | If it fails |
|---|---|---|---|
| G0 | end of Day 1 (Dec 7, 21:00) | SDP installed, `qcc` hello world builds, stock QEMU image boots | continue host work on Day 2 morning while fixing the setup (Ubuntu 22.04 container or chroot, TCG instead of KVM, another x86-64 host) |
| G1 (go/no-go) | Dec 8, 12:00 | a resource manager of mine is attached in a QNX 8.0 QEMU guest | Stele cannot meet the hackathon's Stage 1 requirement (it must build for or run on QNX 8.0). Stop QNX-specific work and re-scope to a host tool built on the portable core, accepting that it is a weaker entry in a more crowded category |
| G2 | end of Day 2 | conformance v1 passes the core tests on QEMU | apply descope items 1 to 6 (§6) |
| G3 | end of Day 4 | torture counts and compat matrix ready | use Dec 11 morning; the video can be recorded in the afternoon |

## 5. Submission checklist

| Item | Requirement | Done |
|---|---|---|
| Public repository | GitHub, public, all source, assets and build/run instructions | [ ] |
| Licence | Apache-2.0 `LICENSE` detected by GitHub and shown in the About section | [ ] |
| QNX version, target, toolchain | README and BUILDING name QNX SDP 8.0, QEMU x86_64, `qcc` | [ ] |
| Evidence of QNX use | README evidence map points to files, functions and logs | [ ] |
| No SDP content | `git ls-files` contains no SDP headers, libraries, binaries or images | [ ] |
| Devpost description | features, functionality, evidence pointers, honest limitations, in English | [ ] |
| Video | under 3:00, public on YouTube, shows Stele running on QNX 8.0 in QEMU, no third-party trademarks or logos, no copyrighted music | [ ] |
| Category | one category selected: Low-level Software (alternative Automotive & Mobility) | [ ] |
| Codelab bonus | codelab URL (PR to `qnx/codelabs`) entered in the form | [ ] |
| Honesty review | every feature has a status; every number is a Stele-own count with a log; no performance comparison with QNX software; no "byte-for-byte compatible" claim | [ ] |
| Novelty | second search done; any close competitor acknowledged in the Devpost text | [ ] |
| Account steps | myQNX, QSC, YouTube, Devpost and GitHub actions done by the maintainer's own accounts | [ ] |

## 6. Descope order

If time runs short, features are cut in this order (first line is cut first). Cutting a feature means its rows in PPS-COMPAT become Not planned, and the docs say so.

| Order | Cut | What remains |
|---|---|---|
| 1 | QPP mirror (built, D-110; cut only if a later change breaks it) | MQTT bridge |
| 2 | Inspector Replay screen | `stele-replay` command-line tool |
| 3 | Inspector light theme, serial transport, export | dark theme over UDP |
| 4 | `aarch64le` build check | x86_64 target of record |
| 5 | Inspector Bridges screen | bridge events in Stream |
| 6 | Inspector Subscribers screen | subscriber counts on Board tiles |
| 7 | MQTT inbound writes | outbound state only |
| 8 | `.notify` groups | `.all` |
| 9 | `?opens` (done, D-93; aligned to the public text in D-98 to D-100) and `[i]` item sets | the rest of the option set |
| 10 | `?f=` filters | unfiltered delta |
| 11 | Soak length | whatever duration fits, reported honestly |

Never cut: the core file API, `?wait` and `?delta`, persistence with recovery, the torture tests, the non-root start, the evidence logs and the video.

## 7. After the hackathon

Planned directions, in rough priority order. None is promised.

- Per-directory locking to reduce contention between unrelated publishers.
- MQTT over TLS and broker authentication by certificate; MQTT 5 user properties for encoding and sequence.
- Two-way QPP mirror, QPP static (catalog) mode and a VSS catalogue generator from a PPS tree. (The one-way QPP mirror is built, D-110.)
- Per-object sync policy (`?sync=always`).
- `critical` publishers and `*@name`, and possibly `?server` objects, if users ask for them.
- A clean-room, source-level helper library for building and parsing PPS text, for programs that used the QNX encoder/decoder API (not binary compatible).
- A one-way importer for 7.1 `/var/pps` directories, if the format can be described from public documentation.
- Raspberry Pi 5 and other `aarch64le` targets.
- Continuous integration for the host build and tests.
