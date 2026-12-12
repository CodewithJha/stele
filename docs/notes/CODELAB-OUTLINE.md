# Codelab outline: move a 7.1 PPS HMI app to QNX 8.0 with Stele, then to QPP or MQTT

Status: **Outline; a draft exists ([codelab/](../../codelab/README.md)).** The draft has its host steps run and its target steps as pending placeholders; it has not been run on QNX. This outline fixes its audience, structure, timing, checkpoints and sample apps so that the full text can be written on Day 4 (Dec 10) and submitted as a pull request to <https://github.com/qnx/codelabs> on Dec 12. Every command below is planned and has not been run.

The codelab is also an entry for the hackathon's Best Codelab/Tutorial bonus. It teaches a task for QNX 8.0: running and then migrating PPS-based software.

## 1. Summary

| Item | Value |
|---|---|
| Title | Move a 7.1 PPS HMI app to QNX 8.0 with Stele, then to QPP or MQTT |
| Duration | about 60 minutes (core path, steps 1 to 7: about 35 minutes) |
| Level | intermediate: comfortable with a Linux shell and reading C |
| Target | QNX SDP 8.0, QEMU x86_64 image built with `mkqnximage` |
| Host | x86-64 Linux (Ubuntu 22.04 or 24.04 are the officially supported SDP 8.0 Linux hosts) |
| Cost | free: QNX Everywhere non-commercial licence, QEMU, Mosquitto, Stele (Apache-2.0) |
| Outcome | the HVAC demo app (our own, 7.1 style) runs on QNX 8.0, survives a server crash, and has one consumer moved to MQTT |

## 2. Audience

- **Primary:** developers who maintain QNX 7.x HMI, cockpit or infotainment code that uses `/pps`, and who are planning a move to QNX 8.0.
- **Secondary:** developers new to QNX who want a hands-on introduction to resource managers and file-based pub/sub on a free QEMU target.

Not covered: the QNX `libpps` encoder/decoder library, PPS server and flow objects, encryption domains (none are provided by Stele; see [PPS-COMPAT.md](../PPS-COMPAT.md)).

## 3. Prerequisites

| Prerequisite | How the codelab helps |
|---|---|
| A myQNX account and a QNX Everywhere licence | links to the QNX Everywhere page; notes that the licence can take up to an hour to appear |
| QNX SDP 8.0 installed with QNX Software Center | points to [BUILDING.md](../BUILDING.md) §2 |
| QEMU and KVM (TCG works, more slowly) | install command for Ubuntu |
| `git`, GNU `make`, a C compiler, Python 3.10+ | install command for Ubuntu |
| Mosquitto broker and clients (step 7) | `sudo apt install mosquitto mosquitto-clients` |
| About 10 GB of free disk space | SDP plus image |

The codelab states clearly that the reader must obtain the SDP themselves and that nothing from the SDP is redistributed.

## 4. Sample apps

All sample apps live in the Stele repository under `demo/` (planned). They are written in the 7.1 style: plain `open()`, `read()`, `write()`, `poll()` on `/pps`, with no Stele-specific calls, so that "runs unchanged" is a real test.

| App | Directory | Role | PPS objects |
|---|---|---|---|
| `hvac-ctl` | `demo/hvac/` | command-line control: writes a setpoint and fan speed | writes `/pps/demo/hvac/control` (`setpoint_c:n:`, `fan:n:`, `mode::`) |
| `hvac-sim` | `demo/hvac/` | simulated climate unit: waits for control changes, moves the temperature towards the setpoint once per second | reads `/pps/demo/hvac/control?wait,delta`; writes `/pps/demo/hvac/status` (`temp_c:n:`, `setpoint_c:n:`, `fan:n:`, `mode::`, `ac:b:`) and `/pps/demo/hvac/zone2` |
| `hvac-panel` | `demo/hvac/` | text "display": prints every status change | reads `/pps/demo/hvac/status?wait,delta` with `poll()` |
| `media-player` | `demo/media/` | simulated player: track title, artist, position | writes `/pps/demo/media/PlayCurrent` (`title::`, `artist::`, `duration:n:`, `time:n:`) |
| `flood` and `gauge` | `demo/flood/` | priority demo: a low-priority flood publisher and a high-priority gauge publisher and subscriber | `/pps/demo/flood/bulk` (non-persistent), `/pps/demo/gauge/speed` |

The HVAC trio is the codelab's main thread. Media and flood are optional extras at the end.

## 5. Steps

| # | Step | Goal | Time | Checkpoint (expected result) |
|---|---|---|---|---|
| 0 | Overview | Understand what PPS was, why 8.0 dropped it, and what Stele and QPP are | 3 min | Reader can name the three migration stages: run unchanged, bridge, rewrite |
| 1 | Boot a QNX 8.0 QEMU target | A running target with SSH from the host | 8 min (after the SDP is installed) | `ssh` into the guest; `uname -a` shows QNX 8.0 |
| 2 | Meet the 7.1 app and watch it fail | See the problem first-hand | 4 min | `hvac-panel` exits with `open /pps/demo/hvac/status: No such file or directory` |
| 3 | Build Stele and put it on the target | Cross-compile with `qcc`, copy binaries | 6 min | `make qnx ARCH=x86_64` produces `build/x86_64/steled`; `scp` succeeds |
| 4 | Start `steled` | `/pps` exists, served by a non-root process | 4 min | `ls /pps` works; `pidin -p steled` shows a non-zero user ID |
| 5 | Run the app unchanged | The three HVAC programs talk through Stele | 5 min | `hvac-panel` prints `temp_c:n:` lines that move towards the setpoint set with `hvac-ctl 21.0` |
| 6 | Crash and recover | Learn what survives a server crash and what clients must do | 5 min | after `kill -9` and the restart loop, `cat /pps/demo/hvac/control` still shows `setpoint_c:n:21.0`; `hvac-panel` reconnects (it uses the reopen pattern) |
| 7 | Bridge to MQTT | See the same state on the host without changing any target code | 8 min | `mosquitto_sub -t 'stele/qemu1/state/#' -v` shows `stele/qemu1/state/demo/hvac/status/temp_c 21.4` and so on |
| 8 | Move one consumer off PPS | Replace `hvac-panel` with an MQTT subscriber on the host; send a setpoint over MQTT | 8 min | the host subscriber shows the same values; `mosquitto_pub -t 'stele/qemu1/set/demo/hvac/control/setpoint_c' -m 23.0` changes the simulation |
| 9 | Optional: mirror into QPP | Build QPP from its own repository, enable the mirror, read a QPP value file | 10 min | `cat '/dev/qpp/stele/demo/hvac/status/temp_c?text'` prints the current temperature |
| 10 | Audit your own code | Find which PPS features your code uses and check them against the compatibility matrix | 5 min | a list of option strings (`?wait`, `?delta`, `?f=`, ...) with a Stele status for each |
| 11 | Wrap-up and clean-up | Migration checklist; shut down the target | 2 min | reader has a written plan for their own app |

### Step notes

**Step 2.** The failure is the whole motivation, so the codelab shows it before installing anything. It also shows the line from the discontinuation notice, with a link.

**Step 4.** The codelab explains three QNX ideas in a few sentences each: a resource manager owns a piece of the pathname space; `steled` keeps only the abilities it needs and runs as a normal user; `?wait` reads are held by not replying to the client's message.

**Step 6.** This step is honest about the limitation in [PPS-COMPAT.md](../PPS-COMPAT.md) deviation D-10: descriptors do not survive a server restart. It shows the reopen pattern as a short loop in prose and a few lines of C: on a read error, close, sleep 200 ms, reopen with the same options, and continue. The codelab points out that unmodified apps without this loop must be restarted.

**Step 7.** Mosquitto 2.x listens only on the loopback interface unless configured. The codelab provides a two-line demo configuration (`listener 1883` and `allow_anonymous true`) and warns that it is for a host-only lab network.

**Step 8.** This is the "strangler" migration pattern: the publisher stays on PPS, one consumer moves to MQTT, and the bridge keeps both in sync. The codelab then lists what a full migration would change next (publishers write MQTT directly, the bridge's inbound allowlist shrinks to nothing, Stele is removed).

**Step 9.** QPP is built from <https://github.com/qnx/qnx-posix-publish-subscribe> following its own README. The codelab does not copy QPP code. It explains the main model difference: QPP value files have one typed value each, so each PPS attribute becomes one QPP value file.

**Step 10.** A one-line `grep` over the reader's source tree for `"/pps` and `?` option suffixes, and a table the reader fills in from PPS-COMPAT.

## 6. Deliverables

| Deliverable | Where | Due |
|---|---|---|
| Codelab text (Markdown, following the format and contribution guidelines of `qnx/codelabs`, to be checked when the PR is prepared) | pull request to <https://github.com/qnx/codelabs> | Dec 12 |
| Sample apps (`demo/hvac/`, `demo/media/`, `demo/flood/`) | this repository | Day 3 (Dec 9) |
| Demo broker config (`demo/mosquitto.conf`) and bridge config (`qnx/bridge.conf`) | this repository | Day 3 |
| Expected outputs for every checkpoint, captured from a real run | `docs/evidence/codelab/` | Day 4 (Dec 10) |
| Screenshots of the inspector during steps 5 to 7 (optional) | in the codelab | Day 4 |

## 7. Writing rules for the codelab

- Every command in the final codelab must have been run on QNX 8.0 in QEMU by me, and its output pasted from that run.
- No claim that Stele is identical to PPS. Link to the compatibility matrix instead.
- No performance numbers about QNX software. Only Stele's own behaviour is shown.
- No QNX logos, no screenshots of QNX documentation pages beyond the quoted notice line with its link.
- Plain English, short steps, one action per instruction, expected output after each command.

## 8. Risks

| Risk | Mitigation |
|---|---|
| `qnx/codelabs` expects a format or tooling that differs from plain Markdown | check the repository's guidelines on Dec 12 before converting; keep the source in plain Markdown so conversion is cheap |
| Readers on unsupported hosts (macOS, ARM) | state the supported hosts up front; point to QNX's own guidance for other hosts |
| QPP build fails for readers | step 9 is optional and clearly marked |
| Networking between guest and host differs (user-mode versus bridged) | the codelab shows how to find the host address from the guest |
