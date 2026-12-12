# Stele product requirements

Status: **Designed**. This document states what Stele must do and how success is judged. The requirement tables are targets, not results. As of 2026-12-07 the host-side pieces of some requirements are built and tested on a Linux host (see the README status); `steled` was also built with `qcc` and run on a QNX 8.0 x86_64 guest under QEMU (TCG; see [evidence/target/](evidence/target/)), but the torture, priority, soak and fuzz requirements (NFR-01 to NFR-03, NFR-05, NFR-06, NFR-08) are not met by that evidence unless the README and [TESTING.md](TESTING.md) say so with a log. Requirement IDs (`US-xx`, `FR-xx`, `NFR-xx`) are referenced from [TESTING.md](TESTING.md) and [ROADMAP.md](ROADMAP.md).

Owner: Priyanshu Jha. Written Dec 7, 2026 (IST).

## 1. Problem

QNX SDP 8.0 discontinued PPS (Persistent Publish/Subscribe). The discontinuation notice says: "PPS and PiPS: Discontinued, alternative: MQTT, RabbitMQ and FastDDS" (<https://qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/general.html>).

PPS was how many QNX 7.x cockpit, infotainment and HMI systems shared state. Publishers and subscribers used plain file calls on `/pps/...`, so the API surface is wide but shallow: hundreds of small programs, scripts and test harnesses that `echo` into and `cat` out of objects. None of the suggested alternatives offers that file API. QNX's own open-source successor, QPP (<https://github.com/qnx/qnx-posix-publish-subscribe>), is file-based too, but it uses a different model (typed signals from a COVESA VSS catalogue, separate value, control and metadata files).

The consequence for a team moving to QNX 8.0 is that every PPS client must be rewritten before anything works, and the rewrite must happen all at once. There is no path where old and new code coexist.

Notes made during the hackathon's project browsing suggested that other entries assume a `/pps` service on QNX 8.0; I have not recorded which entries or re-checked them, so treat this as an unverified impression. The Day 1 search of SDP 8.0 found no `pps` binary, no `libpps` and no `pps.h` (`docs/evidence/day1/sdp-check.log`).

## 2. Product statement

Stele is a PPS-compatible resource manager for QNX 8.0 plus a small set of tools:

- `steled` serves a documented subset of the 7.1 PPS file behaviour at `/pps`, with crash-safe persistence.
- `stele-bridge` mirrors objects to MQTT (and, as a stretch goal, to QPP), so new code can move to the new stack while PPS-style code keeps using /pps (only our demo apps have been tried).
- `stele-replay` records and re-injects delta streams for HMI testing.
- `stele-inspect` shows the live state of `/pps` on a host browser.

Stele is a migration bridge, not a reason to stay on PPS forever. The documentation, the codelab and the bridge are all organised around moving off PPS at the team's own pace.

## 3. Personas

### P1. Meera, HMI developer migrating from QNX 7.1

Maintains a climate-control and media HMI that has 14 programs talking to `/pps`. Her team is moving to QNX 8.0 for a new hardware generation. She needs the existing programs to start and behave the same, so she can port the UI framework first and the middleware later. She reads the compatibility matrix line by line, and she will reject Stele if it silently behaves differently from 7.1.

**Needs:** unchanged `open`/`read`/`write` semantics for the features her apps use; an honest list of what is not supported; persistence that survives a crash; a path to MQTT or QPP.

### P2. Arjun, test engineer for an HMI team

Writes automated tests that drive the HMI by writing to `/pps` control objects and checking `/pps` status objects. He needs repeatable input sequences and a way to see what happened when a test fails.

**Needs:** record and replay of delta streams with the original timing; a live view of every write and wake-up; deterministic behaviour under load; counts he can paste into a bug report.

### P3. Lin, hobbyist learning QNX 8.0 on QEMU

Found old PPS tutorials and wants to follow them on a free QNX 8.0 QEMU image. She does not have a 7.1 licence or a board.

**Needs:** a short build guide that uses only free tools; examples that work from the shell; a codelab with checkpoints.

### P4. A hackathon judge or reviewer

Has a few minutes per entry and may judge from the text, images and video alone. Wants to see real QNX engineering, not a wrapper, and to verify claims quickly.

**Needs:** a README that states the problem in one paragraph; an evidence map that points to files, functions and logs; a video under 3 minutes that shows the system running on QNX 8.0; claims that are marked honestly.

## 4. Goals and non-goals

### Goals

| ID | Goal |
|---|---|
| G1 | A 7.1-style program that uses only the supported subset runs on QNX 8.0 against `steled` without source changes. |
| G2 | No acknowledged persistent write is ever recovered as a corrupt or partial object after `kill -9` or a simulated power cut. |
| G3 | Every behaviour is documented as Supported, Partial, Not planned or Unverified, with a test ID where one exists. |
| G4 | Data written to `/pps` can be consumed over MQTT without changing the publisher. |
| G5 | The system demonstrates QNX-specific techniques: resource-manager framework, deferred replies, `ionotify`, priority inheritance, security policy, boot customisation. |
| G6 | A newcomer can build and run the demo from a clean clone with free tools only, following [BUILDING.md](BUILDING.md). |

### Non-goals

| ID | Non-goal | Reason |
|---|---|---|
| NG1 | Byte-for-byte or binary compatibility with the QNX PPS service | Stele is clean-room from public docs; behaviours the docs do not pin down cannot be matched with certainty |
| NG2 | Implementing the QNX `libpps` encoder/decoder library ABI | Not needed for file-API clients; large surface; separate licence questions |
| NG3 | `?crypt=` encryption domains, `?server`/`?flow` objects, `?cred`, `?hiwater` | Out of the 4-day scope; listed in [PPS-COMPAT.md](PPS-COMPAT.md) |
| NG4 | Reading a 7.1 `/var/pps` persistence directory | Different on-disk format; post-hackathon |
| NG5 | Networked PPS (PiPS) | Discontinued too; MQTT bridge covers remote consumers |
| NG6 | Performance comparisons with QNX-provided software or other systems | Prohibited by the QNX licence terms that apply to entrants; Stele reports only its own counts |
| NG7 | MQTT over TLS, MQTT 5 | Scope; documented as a security limitation in [SECURITY.md](../SECURITY.md) |

## 5. User stories

| ID | Persona | Story | Acceptance (summary) | Priority |
|---|---|---|---|---|
| US-01 | P1 | As an HMI developer, I can `echo "temp_c:n:21.5" >> /pps/demo/hvac/status` and `cat` the object, so shell scripts from 7.1 keep working. | Output matches the documented format; tests `T-OBJ-001`, `T-WR-001` | Must |
| US-02 | P1 | As an HMI developer, my subscriber that opens `?wait,delta` receives each change exactly once, in write order, so my UI updates correctly. | Tests `T-WAIT-001` to `T-WAIT-006`, `T-DELTA-001` to `T-DELTA-008` | Must |
| US-03 | P1 | As an HMI developer, my object state survives a crash of `steled` and a power loss, so the car does not forget the cabin temperature. | Power-cut and `kill -9` suites report 0 corrupt objects; `T-PER-*`, `T-PC-*` | Must |
| US-04 | P1 | As an HMI developer, I can watch every object in a directory through `.all`, so my existing aggregator works. | `T-ALL-*` | Must |
| US-05 | P1 | As an HMI developer, my event loop that uses `ionotify()` or `poll()` on PPS descriptors works. | `T-ION-*` | Must |
| US-06 | P1 | As an HMI developer, I can read a single compatibility matrix that tells me which options my code uses are supported. | [PPS-COMPAT.md](PPS-COMPAT.md) has one row per documented option and qualifier | Must |
| US-07 | P1 | As an HMI developer, I can consume `/pps/demo/hvac/status` from an MQTT client on another machine without changing the publisher. | `T-BRG-001` to `T-BRG-010` | Should |
| US-08 | P1 | As an HMI developer, I can use `.notify` groups and `?notify=id:value` to multiplex many objects on one descriptor. | `T-NTF-*` | Should |
| US-09 | P2 | As a test engineer, I can record a delta stream from `/pps/demo/.all` into a file and replay it into `/pps` at 1x or faster. | `T-RPL-*` | Should |
| US-10 | P2 | As a test engineer, I can see every write, wake-up, journal flush and limit hit live in a browser on my host. | `T-INS-*`; screens in [INSPECTOR-UI.md](INSPECTOR-UI.md) | Should |
| US-11 | P2 | As a test engineer, a flood of writes from a low-priority process does not stop a high-priority subscriber from getting its updates. | Priority demo `T-PRIO-001` reports 0 late updates | Should |
| US-12 | P2 | As a test engineer, a misbehaving client that opens too many descriptors or writes huge values gets an error instead of exhausting `steled`. | `T-LIM-*` | Must |
| US-13 | P3 | As a hobbyist, I can build everything with free tools and boot it in QEMU by following one document. | Clean-clone dry run on Dec 13 | Must |
| US-14 | P3 | As a hobbyist, I can follow a codelab that moves a 7.1 PPS app to QNX 8.0 with Stele and then to MQTT. | [CODELAB-OUTLINE.md](notes/CODELAB-OUTLINE.md) checkpoints pass | Should |
| US-15 | P4 | As a reviewer, I can find the files and logs that prove Stele runs on QNX 8.0 in under two minutes. | README evidence map links to `docs/evidence/` logs | Must |
| US-16 | P4 | As a reviewer, I can see that `steled` does not run as root and only holds the abilities it needs. | `T-SEC-001` to `T-SEC-005`; `pidin` evidence | Must |
| US-17 | P1 | As an HMI developer, I can mark an object or attribute non-persistent with `[n]` or `?nopersist` so volatile values are not written to flash. | `T-QUAL-001` to `T-QUAL-004` | Must |
| US-18 | P1 | As an HMI developer, I can mirror objects into QPP so new QPP-based code can read them. | `T-BRG-020` to `T-BRG-024` (stretch) | Could |

## 6. Functional requirements

Each requirement has an ID, a statement, a verification method and a status. "Test" means an automated test in [TESTING.md](TESTING.md).

### 6.1 Object model and file API (`steled`)

| ID | Requirement | Verification | Status |
|---|---|---|---|
| FR-01 | `steled` attaches a directory pathname (default `/pps`, option `-m`) and serves objects as regular files and directories within it. | Test `T-OBJ-001` | Designed |
| FR-02 | Reading an object returns `@<name>\n` followed by one line per attribute in the form `<name>:<encoding>:<value>\n`, preceded by a qualifier list `[...]` only when a qualifier is set. | `T-OBJ-002`, `T-QUAL-001` | Designed |
| FR-03 | Encodings are passed through uninterpreted. Any encoding token made of lowercase letters and digits, up to 16 bytes, is accepted, including the empty encoding. | `T-OBJ-003` | Designed |
| FR-04 | A `write()` of one or more attribute lines merges them into the object. A single `write()` is applied atomically: all lines or none. | `T-WR-001` to `T-WR-004` | Designed |
| FR-05 | A line `-<name>` deletes the attribute. | `T-WR-005` | Designed |
| FR-06 | Opening with `O_TRUNC`, or calling `ftruncate()`, removes all attributes and generates `#@<name>` for subscribers. | `T-WR-006`, `T-WR-007` | Designed |
| FR-07 | A `read()` with a buffer too small for the next complete unit (object or delta block) fails and returns no data. | `T-RD-001` | Designed |
| FR-08 | Opens are non-blocking by default. A non-blocking read with nothing new for that descriptor returns 0. `?wait`, `fcntl(F_SETFL)` and `ioctl(FIONBIO)` select blocking reads. | `T-RD-002`, `T-WAIT-001` to `T-WAIT-003` | Designed |
| FR-09 | A blocking read with nothing new is held without a reply and completes when the object changes, is truncated or is deleted. | `T-WAIT-004` to `T-WAIT-006` | Designed |
| FR-10 | `?delta` gives the descriptor a change queue. The first read returns all attributes; later reads return only changes, one block per write, in write order, with deletions as `-<name>`. | `T-DELTA-001` to `T-DELTA-008` | Designed |
| FR-11 | Changes made through a descriptor are not queued back to that same descriptor unless it was opened with `?reflect`. | `T-DELTA-006`, `T-OPT-004` | Designed |
| FR-12 | A delta queue larger than its backlog (default 256 KiB, `?backlog=<KiB>`) is discarded and replaced by a single `\|@<name>` purge notification followed by the full object. | `T-DELTA-007`, `T-LIM-004` | Designed |
| FR-13 | Creation, deletion and truncation of objects produce `+@`, `-@` and `#@` notifications to descriptors on the object and on the directory's `.all`. | `T-OBJ-005`, `T-ALL-003` | Designed |
| FR-14 | Each directory has a virtual `.all` object. Full mode returns one changed object per read; delta mode returns queued changes across objects; `?deltadir` returns object names with `+`/`-` prefixes. | `T-ALL-001` to `T-ALL-006` | Designed |
| FR-15 | The mount root has a `.notify` object. Its first read returns a group ID. Objects opened with `?notify=<id>:<value>` cause `<id>:<value>` to be readable on the group descriptor when they have data, and `-<id>:<value>` when they close. | `T-NTF-001` to `T-NTF-005` | Designed |
| FR-16 | `?opens` maintains an `_opens::<readers>,<writers>` attribute and emits `%@<name>.<r>,<w>` notifications. | `T-OPT-001`, `T-OPT-002` | Designed |
| FR-17 | `?f=<attrspec>{+<attrspec>}` filters notifications by attribute name, by deletion (`-attr`), and by comparison (`<`, `<=`, `>`, `>=`, `=`, `==`, `!=`; integers as `long long`, strings for `=`, `==`, `!=`). | `T-FLT-001` to `T-FLT-008` | Designed |
| FR-18 | `[n]` and `[-n]` set and clear non-persistence on objects and attributes; `?nopersist` makes the object non-persistent. | `T-QUAL-001` to `T-QUAL-004` | Designed |
| FR-19 | `[i]` and `[-i]` add and remove items of a set attribute with a trailing separator; duplicates are ignored. | `T-QUAL-005` to `T-QUAL-008` | Designed |
| FR-20 | `ionotify()` with `_NOTIFY_COND_INPUT`, and `poll()`/`select()` with `POLLIN`/`POLLRDNORM`, report readiness when a read would return data. | `T-ION-001` to `T-ION-005` | Designed |
| FR-21 | `mkdir`, `rmdir` (empty only), `unlink`, `readdir`, `stat` and `fstat` work on the tree. | `T-OBJ-006` to `T-OBJ-010` | Designed |
| FR-22 | Unknown open options are rejected with `EINVAL`; documented but unsupported options (`crypt`, `server`, `flow`, `cred`, `hiwater`, `critical` unless the stretch lands) are rejected with `ENOTSUP`. | `T-OPT-010` | Designed |

### 6.2 Persistence

| ID | Requirement | Verification | Status |
|---|---|---|---|
| FR-30 | Objects, attributes and directories are persistent by default and restored before `/pps` is attached at start-up. | `T-PER-001` | Designed |
| FR-31 | Every persistent change is appended to a write-ahead journal as one record with a CRC32 before the writer is replied to. | `T-PER-002` | Designed |
| FR-32 | The fsync policy is selectable: `always`, `group:<ms>` (default `group:50`) or `none` (no persistence). `fsync()` on a descriptor forces the journal to stable storage before it returns. | `T-PER-003` to `T-PER-005` | Designed |
| FR-33 | Recovery discards a torn or corrupt journal tail, keeps a copy in `quarantine/`, and never applies a partial record. | `T-PER-006` to `T-PER-010`, `T-PC-001` | Designed |
| FR-34 | The journal is compacted into a snapshot with an atomic replace protocol when it exceeds 4 MiB or 65 536 records, and on orderly shutdown. | `T-PER-011` to `T-PER-014` | Designed |
| FR-35 | If the journal cannot be written (for example `ENOSPC`), persistent writes fail with that error, non-persistent writes continue, and a `journal_error` event is emitted. | `T-PER-015` | Designed |

### 6.3 Security, limits, start-up

| ID | Requirement | Verification | Status |
|---|---|---|---|
| FR-40 | `steled` keeps only the process manager abilities it needs (pathname attach and those named in [ARCHITECTURE.md](ARCHITECTURE.md) §8), locks them, then switches to a non-root user given with `-U uid:gid`. | `T-SEC-001`, `T-SEC-002` | Designed |
| FR-41 | A `secpol` policy for `steled` and `stele-bridge` is shipped in `qnx/secpol/stele.secpol`. | `T-SEC-003` | Designed |
| FR-42 | Object permissions follow POSIX mode bits set at creation (`open(..., O_CREAT, mode)`, `mkdir(..., mode)`), checked with `iofunc_check_access()`. | `T-SEC-004` | Designed |
| FR-43 | Configurable limits (defaults in [ARCHITECTURE.md](ARCHITECTURE.md) §10) return an error and emit a `lim` event when exceeded. | `T-LIM-001` to `T-LIM-010` | Designed |
| FR-44 | The QEMU image starts `steled` at boot through `qnx/stele-start.sh` and restarts it if it exits. | `T-SEC-005`, boot log | Planned |

### 6.4 Tools

| ID | Requirement | Verification | Status |
|---|---|---|---|
| FR-50 | `stele-bridge` publishes every exported attribute change to MQTT 3.1.1 topic `<prefix>/state/<path>/<attr>` as a retained message at the configured QoS (0 or 1). | `T-BRG-001` to `T-BRG-004` | Designed |
| FR-51 | `stele-bridge` writes inbound messages on `<prefix>/set/<path>/<attr>` into `/pps` only for paths in its inbound allowlist. | `T-BRG-005`, `T-BRG-006` | Designed |
| FR-52 | `stele-bridge` reconnects with capped exponential backoff and republishes current state after reconnecting. | `T-BRG-007`, `T-BRG-008` | Designed |
| FR-53 | `stele-bridge` mirrors exported attributes into QPP signals under a configured root. | `T-BRG-020` to `T-BRG-024` | Stretch |
| FR-54 | `stele-replay -r <path>/.all -o <file>` records a delta stream to a `.stelerec` file; `stele-replay -s <speed> <file>` re-injects it. | `T-RPL-001` to `T-RPL-006` | Designed |
| FR-55 | `steled -e udp:<host>:<port>` (or `-e serial:<dev>:<baud>`) emits the event stream defined in [INSPECTOR-UI.md](INSPECTOR-UI.md) §3; it is off by default. | `T-INS-001`, `T-INS-002` | Designed |
| FR-56 | `stele-inspect` shows the screens in [DESIGN.md](DESIGN.md) §5 from that event stream and never writes to the target. | `T-INS-003` to `T-INS-010` | Designed |
| FR-57 | Demo programs for HVAC, media and the flood/gauge priority demo use only `open`, `read`, `write`, `close`, `ionotify` and `poll` on `/pps`. | Code review; codelab | Planned |

## 7. Non-functional requirements

All numbers are targets for Stele's own behaviour, measured by Stele's own tests. None of them is a comparison with QNX-provided software.

| ID | Requirement | Target | How it is checked |
|---|---|---|---|
| NFR-01 | Crash safety under `kill -9` | 500 consecutive `kill -9` cycles under write load, 0 corrupt objects, 0 lost acknowledged persistent writes | `T-PC-010` |
| NFR-02 | Crash safety under simulated power loss in `always` mode | 200 QEMU `system_reset` cycles, 0 corrupt objects, 0 lost acknowledged writes | `T-PC-020` |
| NFR-03 | Crash safety under simulated power loss in `group:50` mode | 200 cycles, 0 corrupt objects, recovered state is a prefix of the acknowledged write sequence | `T-PC-021` |
| NFR-04 | Torn-write recovery | journal truncated at every byte offset of a 1 000-record journal recovers to the expected prefix, 0 failures | `T-PC-001` |
| NFR-05 | Parser robustness | 4 fuzz targets, 1 hour each under AddressSanitizer and UndefinedBehaviorSanitizer, 0 crashes, 0 leaks | `T-FZ-001` to `T-FZ-004`. Status (2026-12-08): 9 targets ran under ASan and UBSan for 30 to 60 minutes each (not 1 hour each: only fuzz_journal ran 60 minutes), 0 crashes and 0 leaks in the timed runs, 1 finding before them (fixed, D-101); see [evidence](evidence/fuzz/SUMMARY.md). The 1-hour-per-target figure is not met for 8 of 9 targets |
| NFR-06 | Priority behaviour | during a 60 s flood at priority 8, a priority-21 subscriber receives every update of a 100 Hz priority-20 publisher with 0 updates later than 20 ms, as counted by the demo's own subscriber | `T-PRIO-001` |
| NFR-07 | Bounded memory | `steled` resident object data never exceeds the `mem` limit (default 64 MiB) plus fixed overhead; checked by the limits suite | `T-LIM-008` |
| NFR-08 | Soak | 8 hours of mixed load with no `steled` exit, 0 unexpected errors, and `steled` resident memory flat (within 5 %) after the first hour | `T-SOAK-001` |
| NFR-09 | Least privilege | `steled` runs with a non-zero uid and gid, and with no abilities beyond the list in ARCHITECTURE §8 | `T-SEC-001`, `T-SEC-002` |
| NFR-10 | Portability of the core | the portable core compiles with no QNX headers and no warnings under `-std=c11 -Wall -Wextra -Werror` on gcc and clang | host CI script |
| NFR-11 | Free tools only | building and testing need only the free QNX Everywhere SDP, QEMU and open-source tools | clean-clone dry run |
| NFR-12 | Documentation honesty | every feature and every compatibility row has a status; every published number is a Stele-own count | review checklist in ROADMAP §5 |
| NFR-13 | Inspector accessibility | text contrast at least 4.5:1, every state has a non-colour signal, full keyboard use | [DESIGN.md](DESIGN.md) §7 checks |
| NFR-14 | Start-up time bound | recovery reads at most one snapshot plus one 4 MiB journal (plus one in-progress journal), so start-up work is bounded by the `mem` limit | `T-PER-016` |

## 8. Success metrics

| Metric | Target by submission (Dec 14) |
|---|---|
| Compatibility rows with status Supported or Partial and a passing test | at least 30 of the rows in [PPS-COMPAT.md](PPS-COMPAT.md) |
| Conformance tests passing on QEMU x86_64 | 100 % of implemented tests; failures listed as deviations |
| Power-cut and `kill -9` cycles with 0 corrupt objects | NFR-01 to NFR-03 met, numbers published as counts |
| Fuzz hours with 0 crashes | at least 4 (NFR-05) |
| Our own demo apps running against `steled` | HVAC, media and flood/gauge |
| MQTT bridge round trip shown in the video | yes |
| Clean-clone dry run | completed Dec 13 with no undocumented step |
| Video | under 3:00, shows QNX 8.0 in QEMU |
| Codelab | PR opened to `github.com/qnx/codelabs` by Dec 12 |

## 9. Prioritisation (MoSCoW)

| Must | Should | Could | Won't (this hackathon) |
|---|---|---|---|
| FR-01 to FR-10, FR-13, FR-20, FR-21, FR-30 to FR-35, FR-40, FR-42, FR-43; NFR-01, NFR-02, NFR-04, NFR-09, NFR-10, NFR-11, NFR-12 | FR-11, FR-12, FR-14 to FR-19, FR-22, FR-41, FR-44, FR-50 to FR-52, FR-54 to FR-57; NFR-03, NFR-05 to NFR-08, NFR-13, NFR-14 | FR-53 (QPP), `critical` publishers, aarch64 build check | `?crypt`, `?server`, `?flow`, `?cred`, `?hiwater`, `libpps` ABI, `/var/pps` import, MQTT TLS, MQTT 5 |

The descope order, if the schedule slips, is in [ROADMAP.md](ROADMAP.md) §6.

## 10. Mapping to the hackathon

### 10.1 Category

- **Primary: Low-level Software.** `steled` is a resource manager built directly on the QNX resource-manager framework, with no DDK library. QNX staff confirmed in the hackathon forum that a resource-manager-based driver without a DDK library fits this category. The submission text must argue that a pathname-space system service is in the same family as a driver.
- **Alternative: Automotive & Mobility.** The cockpit and HMI use case fits, but the field is likely to be more crowded. Decision on Dec 10.

### 10.2 Judging criteria (equally weighted)

| Criterion | What Stele offers | Requirements that carry it |
|---|---|---|
| Technological Implementation | A non-trivial resource manager: deferred replies, per-OCB delta engine, write-ahead journal with recovery, `ionotify`, security policy, fuzzing, power-cut torture, all on QNX 8.0 | FR-01 to FR-35, FR-40, NFR-01 to NFR-05 |
| Design | A complete product: daemon, bridge, replay tool, inspector, sample apps, compatibility matrix, codelab | FR-50 to FR-57, NFR-13, US-13 |
| Potential Impact | A specific, named gap in QNX 8.0 for the cockpit and HMI market, with a migration path to QNX's own QPP and to MQTT | US-01 to US-08, FR-50 to FR-53 |
| Innovation and AI Creativity | Restoring a removed OS service as a microkernel resource manager and turning it into the bridge to the new stack. This is the weakest criterion: Stele has no AI feature and will not invent one | - |

### 10.3 Bonus prizes

- **Best use of QNX-specific Technologies:** resource managers (FR-01), message passing and deferred replies (FR-09), priority inheritance (NFR-06), security policies (FR-40, FR-41), startup and boot customisation (FR-44), microkernel fault isolation (NFR-01).
- **Best Codelab/Tutorial:** the migration codelab (US-14), submitted as a PR to `github.com/qnx/codelabs`.

## 11. Assumptions

- A free QNX Everywhere licence and SDP 8.0 install are obtained on Day 1. If the SDP cannot be installed and a QNX 8.0 QEMU image cannot be booted by Dec 8 noon IST, the project stops and the go/no-go gate G1 in [ROADMAP.md](ROADMAP.md) §4 applies.
- The QNX 8.0 resource-manager APIs used here (`resmgr_attach`, `iofunc_*`, `MsgReply`, `iofunc_notify*`, `procmgr_ability`) behave as in their public documentation. Anything not confirmed is to be verified against SDP 8.0.
- The guest filesystem in QEMU honours `fsync()`. Stele's tests check only that Stele's own journal never yields a corrupt object; they make no claim about the filesystem.

## 12. Risks

| ID | Risk | Likelihood / impact | Mitigation and fallback |
|---|---|---|---|
| R1 | QNX SDP 8.0 does not install or a QEMU image does not boot on the development host (host OS not on the supported list, nested virtualisation unavailable) | High / blocks everything QNX-specific | Day 1 starts the install first; use an Ubuntu 22.04 container or chroot; QEMU TCG if KVM fails; another x86-64 host. Go/no-go at Dec 8 noon IST |
| R2 | Steps that only the account holder can do (myQNX licence, QNX Software Center login, YouTube upload, Devpost submission, codelab PR) are delayed | Certain to be required / high | Do them first on each day they are due; checklist in ROADMAP §5 |
| R3 | Another entrant publishes a PPS-compatible service | Medium / reduces novelty | Repeat the novelty search on Dec 10 and Dec 12; if needed, lead with the bridge, crash-safety evidence and codelab |
| R4 | Judges read Stele as "legacy compatibility that QNX chose to drop" | Medium / lowers Impact | Frame Stele as a migration bridge to QPP and MQTT; cite the discontinuation notice; show the bridge in the video |
| R5 | Innovation score is weak | High / one criterion | Do not invent an AI feature; win on Implementation, Design and Impact |
| R6 | 7.1 semantics that the docs do not pin down (delta coalescing, errno values, purge details) differ from real PPS | Medium / compatibility surprises | Claim a documented subset only; list every unpinned behaviour as an open question |
| R7 | Licence terms forbid publishing evaluations or comparisons of QNX-provided software | Low if careful / disqualification risk | Publish only Stele's own counts; no timing tables of QNX services; no QNX-vs-other charts |
| R8 | QPP does not build or its licence wording is ambiguous (Apache-2.0 `LICENSE.md` but "All rights reserved" in the README header) | Medium / stretch lost | Never vendor QPP; build it separately from its repository; MQTT-only fallback |
| R9 | Power-cut results depend on the guest filesystem | Medium / misleading claims | Claim only Stele-level invariants; describe the filesystem used |
| R10 | Trademark misuse ("PPS", "QNX") | Low | Use "PPS-compatible"; non-affiliation notice; no logos in the video |
| R11 | Inspector looks generic or unfinished | Medium / lowers Design | Follow [DESIGN.md](DESIGN.md); cut screens before cutting polish (ROADMAP §6) |
| R12 | QEMU TCG timing noise makes the priority demo inconclusive | Medium / weaker demo | Use KVM if available; report counts only; describe the run conditions |
| R13 | A 7.1 client cannot survive `steled` restarting (stale descriptors) | Certain for unmodified clients / user surprise | Document honestly; demo apps include a reopen loop; restart is still faster than a reboot |
| R14 | Scope too large for 4 build days | High / unfinished features | Descope order in ROADMAP §6; Dec 11 to 13 buffer |
