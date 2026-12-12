# Stele test plan

Status: **Designed; implemented on the host and, in part, on the QNX 8.0 target (2026-12-07; the counts in this paragraph are that date, history; the current host total is 291 run, 288 passed, 0 failed, 3 skipped, see the README).** Host (Phase I1, clean tree, gcc with and without asan, and clang): 222 tests, 220 pass, 0 fail, 2 skipped (T-PER-017 and T-PER-018); the Phase H logs are in [evidence/phaseh/](evidence/phaseh/) (204 tests, 3 skipped, T-BRG-032 was one of them) (T-PER-017 and T-PER-018 are target-only, T-BRG-032 was skipped then; since Phase I1 it runs when Mosquitto is installed, see §9). Target (QEMU x86_64, TCG): `tests/conformance/run.sh` 40 of 40 TAP lines pass (T-OBJ-001..012, T-WR-001..010, T-RD-001..005, T-WAIT-001..007, T-ION-001..005, T-PER-017, T-PER-018) and `tests/conformance/persist.sh` 9 of 9 (orderly restart, `kill -9`). Logs: `docs/evidence/target/`. Day 4 (same date): the full runner on the final guest gives 84 TAP lines, 82 pass, 0 fail, 2 skipped ([evidence](evidence/target/conformance-day4.tap), includes the new T-OBJ-013); T-LIM-001 to T-LIM-010 pass 10 of 10, T-SEC-001 to T-SEC-009 pass, T-RPL-001 to T-RPL-005 pass 5 of 5 and T-BRG-001 to T-BRG-008 pass 8 of 8 on the guest (see §9). Earlier the same day: the rest of the conformance suite ran on the target (83 TAP lines, 81 pass, 2 skipped, D-72) and reduced torture ran (D-74): T-PC-010 334 cycles, T-PC-020 34 QEMU process kills and T-PC-021 33, 0 corrupt objects. The planned 500 and 200 cycle counts were not reached.

Contents

1. [Principles](#1-principles)
2. [Test ID scheme](#2-test-id-scheme)
3. [Unit tests (host)](#3-unit-tests-host)
4. [Conformance tests (target)](#4-conformance-tests-target)
5. [Persistence tests](#5-persistence-tests)
6. [Power-cut and kill torture](#6-power-cut-and-kill-torture)
7. [Priority demo](#7-priority-demo)
8. [Fuzzing](#8-fuzzing)
9. [Limits, security, bridge and tools](#9-limits-security-bridge-and-tools)
10. [Soak](#10-soak)
11. [Reporting rules](#11-reporting-rules)
12. [Pass criteria and requirement coverage](#12-pass-criteria-and-requirement-coverage)

## 1. Principles

- **Evidence over claims.** A feature is called working only when its tests pass on QNX 8.0 in QEMU, and the raw log is committed under [docs/evidence/](evidence/README.md).
- **Counts only.** Results are published as counts from Stele's own test programs: tests passed, cycles survived, objects verified, fuzz executions, crashes found. Stele never publishes performance evaluations or comparisons of QNX-provided software (see §11).
- **Host first.** Everything that does not need QNX runs on the Linux host: unit tests, fuzzing, journal truncation at every byte offset, compaction crash injection. The target runs the conformance suite and the system-level torture.
- **Independent oracles.** Persistence and torture tests compare `steled`'s recovered state with a separate model built from the test's own write log, not with `steled`'s own idea of what it wrote.
- **TAP output.** Every runner prints Test Anything Protocol lines (`ok 12 - T-WR-002 multi-line write is atomic`), so logs are uniform and easy to count.

## 2. Test ID scheme

Format: `T-<AREA>-<NNN>`. Numbers are stable once assigned; removed tests leave gaps.

| Area | Covers | Runs on |
|---|---|---|
| `OBJ` | objects, directories, names, read format | target |
| `WR` | writes, merge, delete, truncate, atomicity | target |
| `RD` | read rules: buffer size, non-blocking, atomic reads | target |
| `WAIT` | `?wait`, blocking mode switches, unblock | target |
| `DELTA` | delta mode, reflect, backlog | target |
| `ALL` | `.all`, `?deltadir` | target |
| `NTF` | `.notify` groups | target |
| `OPT` | other open options | target |
| `FLT` | `?f=` filters | host (parser) and target |
| `QUAL` | `[n]`, `[i]` qualifiers | target |
| `ION` | `ionotify()`, `poll()`, `select()` | target |
| `PER` | journal, snapshot, recovery, compaction | host and target |
| `PC` | power-cut and kill torture | host (001 to 009), target (010 and above) |
| `FZ` | fuzz targets | host |
| `PRIO` | priority demo | target |
| `LIM` | limits | target |
| `SEC` | privileges, policy, permissions | target |
| `BRG` | MQTT bridge (001 to 019), QPP mirror (020 and above) | host and target |
| `RPL` | `stele-replay` | host and target |
| `INS` | inspector and event stream | host |
| `SOAK` | long runs | target |
| `UNIT` | module unit tests | host |

## 3. Unit tests (host)

Unit tests live in `tests/unit/` and use a small assertion harness written for Stele (no external framework). They link `libstelecore.a` built for the host. Run with `make test`; `make asan` runs them again under AddressSanitizer and UndefinedBehaviorSanitizer.

| ID | Module | What |
|---|---|---|
| T-UNIT-001 | `attr.c` | parse valid lines for every documented encoding; round-trip parse and render |
| T-UNIT-002 | `attr.c` | reject invalid names, missing colons, NUL bytes, over-long tokens |
| T-UNIT-003 | `attr.c` | qualifier parsing: `[n]`, `[-n]`, `[i]`, `[-i]`, combinations, unknown letters |
| T-UNIT-004 | `tree.c` | create, delete, lookup, depth and name limits |
| T-UNIT-005 | `tree.c` | merge semantics, deletion, truncation, version counter |
| T-UNIT-006 | `tree.c` | item sets: add, remove, duplicates, null items |
| T-UNIT-007 | `delta.c` | one block per write; reflect rule; ordering across objects in `.all` |
| T-UNIT-008 | `delta.c` | backlog accounting and purge; `backlog_total` purges the largest queue |
| T-UNIT-009 | `delta.c` | render as many blocks as fit; `EMSGSIZE` when the first block does not fit |
| T-UNIT-010 | `opts.c` | every option, combinations, unknown and unsupported options |
| T-UNIT-011 | `opts.c` | filter expressions: operators, escapes, integer parsing edge cases (`LLONG_MIN`, overflow, leading `+`) |
| T-UNIT-012 | `journal.c` | CRC32 check value `0xCBF43926`; the worked example record in [PERSISTENCE.md](PERSISTENCE.md) §3.6 byte for byte |

## 4. Conformance tests (target)

The conformance suite runs on the QNX 8.0 guest against a fresh `steled` with a temporary mount (`-m /pps-test -p /tmp/stele-test`). It is a POSIX shell runner, `tests/conformance/run.sh`, plus a small C helper, `ppsprobe`, for operations the shell cannot express (reads with an exact buffer size, blocking with a timeout, `ionotify()`, `poll()`, `fcntl()`, signals). Every test maps to a row in [PPS-COMPAT.md](PPS-COMPAT.md).

### 4.1 Objects and writes

| ID | Test | Compat row |
|---|---|---|
| T-OBJ-001 | `/pps-test` is attached and listable | C-01 |
| T-OBJ-002 | `cat` of an object prints `@name` and one line per attribute | C-05, C-21 |
| T-OBJ-003 | values with every documented encoding and a custom one round-trip unchanged | C-06 |
| T-OBJ-004 | invalid object and attribute names are rejected | C-03, C-04 |
| T-OBJ-005 | create and delete produce `+@name` and `-@name` for openers | C-11, C-27 |
| T-OBJ-006 | `mkdir` creates a directory with `.all` | C-02 |
| T-OBJ-007 | `rmdir` succeeds on empty and fails with `ENOTEMPTY` on non-empty directories | C-02 |
| T-OBJ-008 | `rm` deletes an object | C-11 |
| T-OBJ-009 | `ls -a` lists objects, `.all`, and `.notify` at the root | C-02 |
| T-OBJ-010 | `stat` reports size and modification time as specified | C-16 |
| T-OBJ-011 | attribute order is ignored by the checker (sorted comparison), documenting that order is not guaranteed | C-12 |
| T-OBJ-012 | names starting with `.` are rejected | C-03 |
| T-OBJ-013 | (Stele) `open(O_CREAT\|O_EXCL)` creates a missing object and fails with `EEXIST` on an existing one (D-80) | C-11 |
| T-OBJ-014 | (Stele) encodings are passed through unchanged, invalid `:json:` and `:b64:` values included; a rewrite may change the encoding (D-112) | C-06 |
| T-UNIT-014 | `tests/unit/test_enc.c`: the same on the core, plus no NUL, the 32 KiB value limit and the 16-character encoding token (host only) | C-06 |
| T-UNIT-015 | `tests/unit/test_enc.c`: a plain open reads the object once, then 0 bytes with no error, per descriptor (host only) | C-17 |
| T-WR-001 | `echo >>` adds and replaces attributes, keeps others | C-07 |
| T-WR-002 | a multi-line `write()` is applied as one unit | C-10 |
| T-WR-003 | a write with one invalid line changes nothing and fails with `EINVAL` | C-10 |
| T-WR-004 | two writers in tight loops never produce a mixed object (each writes `a` and `b` with equal values) | C-10 |
| T-WR-005 | `-name` deletes an attribute | C-08 |
| T-WR-006 | `O_TRUNC` clears the object and sends `#@name` | C-09 |
| T-WR-007 | `ftruncate()` clears the object | C-09 |
| T-WR-008 | writes larger than the `write` or `value` limit fail with `EFBIG` | C-58 |
| T-WR-009 | shell `>` truncates then writes; `>>` merges | C-07, C-09 |
| T-WR-010 | writes to `.all` fail; `@name` lines follow the rule in C-62 | C-62 |

### 4.2 Reads, waiting and delta

| ID | Test | Compat row |
|---|---|---|
| T-RD-001 | a read with a buffer one byte too small fails with `EMSGSIZE`; the next read with a big enough buffer returns the full unit | C-13 |
| T-RD-002 | a second non-blocking read with no change returns 0; `cat` terminates | C-17 |
| T-RD-003 | 10 000 reads during concurrent writes never return a torn object | C-14 |
| T-RD-004 | `lseek()` succeeds and does not change what is read | C-15 |
| T-RD-005 | after deletion, reads return 0 and writes fail with `ENOENT` | C-11 |
| T-RD-006 | (Stele) a plain open never blocks: nothing new returns 0 at once, a change by another descriptor is read once (D-112) | C-17 |
| T-WAIT-001 | `?wait` read blocks until a change (checked with a 2 s timeout that must not fire before the change) | C-18 |
| T-WAIT-002 | clearing `O_NONBLOCK` with `fcntl()` makes reads block | C-19 |
| T-WAIT-003 | `ioctl(FIONBIO)` with 0 makes reads block | C-19 |
| T-WAIT-004 | a change wakes every waiting reader on the object exactly once | C-18 |
| T-WAIT-005 | truncation and deletion wake waiting readers with `#@name` and `-@name` | C-18, C-27 |
| T-WAIT-006 | a signal delivered to a waiting reader ends the read with `EINTR` | C-20 |
| T-WAIT-007 | with readers at priorities 10, 21 and 15 waiting, replies are sent in order 21, 15, 10 (checked from `steled`'s `wk` event order and the readers' own receive order) | ARCHITECTURE §7.3 |
| T-DELTA-001 | the first delta read returns all attributes | C-22 |
| T-DELTA-002 | later reads return only changed attributes | C-22 |
| T-DELTA-003 | deleted attributes appear as `-name` | C-24 |
| T-DELTA-004 | N writes produce N blocks in order | C-22 |
| T-DELTA-005 | several blocks are returned in one read when they fit | C-22 |
| T-DELTA-006 | a descriptor does not receive its own changes without `?reflect` | C-25 |
| T-DELTA-007 | exceeding `?backlog=1` produces `\|@name` followed by the full object | C-26 |
| T-DELTA-008 | full and delta on one descriptor follow ARCHITECTURE §6.1 | C-23 |
| T-ALL-001 | `.all` in full mode returns one changed object per read, in change order | C-30 |
| T-ALL-002 | `.all?delta` returns blocks for several objects | C-32 |
| T-ALL-003 | `.all` receives `+@`, `-@` and `#@` for objects in its directory | C-27 |
| T-ALL-004 | `?deltadir` returns `+name` and `-name` only | C-33 |
| T-ALL-005 | `.all` ignores objects in subdirectories | C-32 |
| T-ALL-006 | `.all?delta,f=temp_c` filters across objects | C-36 |
| T-NTF-001 | the first read of `.notify` returns a group ID of under 16 characters and a newline | C-34 |
| T-NTF-002 | a member opened with `?notify=<id>:hvac` makes `<id>:hvac` readable when it has data | C-34 |
| T-NTF-003 | closing the member makes `-<id>:hvac` readable | C-34 |
| T-NTF-004 | three members in one group are indicated independently | C-34 |
| T-NTF-005 | an unknown group ID fails with `EINVAL` | C-34 |

### 4.3 Options, filters, qualifiers, readiness

| ID | Test | Compat row |
|---|---|---|
| T-OPT-001 | `?opens` maintains `_opens::r,w` for `O_RDONLY`, `O_WRONLY`, `O_RDWR` | C-35 |
| T-OPT-002 | `%@name.r,w` notifications on open and close, the opener's own open included | C-35 |
| T-OPT-003 | comma-separated options combine | C-39 |
| T-OPT-004 | `?reflect` delivers the descriptor's own changes | C-25 |
| T-OPT-005 | `?nopersist` object is gone after restart | C-37 |
| T-OPT-006 | `?backlog=<n>` sets the limit; values above 4096 KiB fail | C-26 |
| T-OPT-007 | `?verbose=3` is accepted and appears in the `open` event | C-38 |
| T-OPT-008 | the 7.1 example: `O_RDWR` with `?opens` reads `%@test_obj.1,1`, then an `O_WRONLY` open gives `%@test_obj.1,2` | C-35 |
| T-OPT-009 | host only: `.all` gets no `%@` line, none after delete, counts do not bump the version | C-35 |
| T-OPT-010 | unknown options fail with `EINVAL`; `crypt`, `server`, `flow`, `cred`, `hiwater`, `critical` fail with `ENOTSUP` | C-31, C-40 to C-45 |
| T-FLT-001 | `f=temp_c` delivers only changes to `temp_c` | C-36 |
| T-FLT-002 | `f=-temp_c` delivers deletions of `temp_c` | C-36 |
| T-FLT-003 | `f=temp_c<20` integer comparison | C-36 |
| T-FLT-004 | `<=`, `>`, `>=` | C-36 |
| T-FLT-005 | string `=`, `==`, `!=` | C-36 |
| T-FLT-006 | `\+` escape in a compared value | C-36 |
| T-FLT-007 | several attrspecs joined with `+` | C-36 |
| T-FLT-008 | full mode with a matching filter returns the whole object; delta mode only the listed attributes | C-36 |
| T-QUAL-001 | `[n]` attribute is gone after restart; others remain | C-46 |
| T-QUAL-002 | `[n]` on the object line makes the object non-persistent | C-47 |
| T-QUAL-003 | `[-n]` makes it persistent again | C-48 |
| T-QUAL-004 | reads show `[n]` only when set | C-49 |
| T-QUAL-005 | `[i]tools::hammer,` adds an item | C-50 |
| T-QUAL-006 | `[-i]tools::hammer,` removes it | C-50 |
| T-QUAL-007 | duplicate items are ignored | C-50 |
| T-QUAL-008 | null items are allowed | C-50 |
| T-ION-001 | `ionotify()` with a pulse fires on a change | C-28 |
| T-ION-002 | after firing, no second pulse until re-armed | C-28 |
| T-ION-003 | `poll()` returns `POLLIN` and `POLLRDNORM` when readable, times out when not | C-29 |
| T-ION-004 | `select()` behaves the same | C-29 |
| T-ION-005 | two descriptors on one object have independent readiness | C-28 |

## 5. Persistence tests

| ID | Test | Runs on |
|---|---|---|
| T-PER-001 | objects, directories and attributes survive an orderly restart | host and target |
| T-PER-002 | each persistent write is in the journal before the reply (the test kills the process right after the reply with a fault hook and recovers); also checks the worked example record | host |
| T-PER-003 | `-S always`: every acknowledged write is durable (fault hook drops unsynced data) | host |
| T-PER-004 | `-S group:50`: loss limited to writes after the last completed group fsync | host |
| T-PER-005 | `fsync()` on a descriptor makes the latest change durable in `group` mode | host and target |
| T-PER-006 | a torn final record is truncated, quarantined and reported in `rc` | host |
| T-PER-007 | a CRC mismatch in the middle stops replay at that record | host |
| T-PER-008 | the quarantine file holds exactly the discarded bytes | host |
| T-PER-009 | a sequence gap is treated as corruption | host |
| T-PER-010 | a wild `payload_len` (for example `0xFFFFFFF0`) never causes a large allocation | host |
| T-PER-011 | compaction starts at 4 MiB or 65 536 records | host |
| T-PER-012 | generations increase by one; never more than one `journal.tmp` | host |
| T-PER-013 | recovery uses `journal.tmp` when it continues the sequence | host |
| T-PER-014 | orderly shutdown leaves a snapshot and an empty journal | host and target |
| T-PER-015 | `ENOSPC` on append: write fails, tree unchanged, `journal_error` emitted, non-persistent writes still work | host (fault hook) |
| T-PER-016 | start-up with a full 64 MiB snapshot and a 4 MiB journal completes and recovers the expected state | host |
| T-PER-017 | `-S none` writes nothing under `/var/stele` | target |
| T-PER-018 | a second `steled` on the same directory exits with the lock error | target |
| T-PER-019 | `-R` quarantines an invalid snapshot and starts empty | host |

Host persistence tests use a thin file-operations table in `journal.c` (`stele_fs_ops`: open, write, fsync, rename, ftruncate) that tests can replace with a fault-injecting version. The fault hook can fail a call, write only part of a buffer, or "lose" everything written since the last `fsync()`, which models a power cut at the level Stele depends on.

## 6. Power-cut and kill torture

### 6.1 Host

| ID | Test | Method | Pass |
|---|---|---|---|
| T-PC-001 | truncation at every byte offset | generate a reference write log of 1 000 random writes (sets, deletes, truncates, creates, deletes of objects, `[n]` mixed in); build the journal; for every byte offset from 40 to the end, copy the journal truncated at that offset and run recovery; compare with a model that applied the first *k* complete records | for every offset, the recovered state equals the model at the largest *k* whose records end at or before the offset; 0 failures |
| T-PC-002 | random corruption | 10 000 runs, each flipping one random bit in a random record | recovery stops at the damaged record; prefix property holds; 0 crashes |
| T-PC-003 | compaction crash points | stop the compaction protocol after each of its file-system calls (§6.2 of PERSISTENCE), and with the "lose unsynced data" fault applied | every crash point recovers to the same logical state |

### 6.2 Target

The target torture uses two planned programs on the guest:

- `torture-writer` writes to 64 objects `/pps/torture/o00` to `/pps/torture/o63`. Each write sets `seq:n:<K>` and `sum::<crc32 of name and K>` in one `write()`. After each write returns, it prints `ACK <object> <K>` to the serial console.
- `torture-verify` reads every torture object after a restart and prints `<object> <seq> <sum ok|BAD>`.

| ID | Test | Method | Pass |
|---|---|---|---|
| T-PC-010 | `kill -9` under load | on the guest, a loop starts `steled`, starts `torture-writer`, waits a random 0.5 to 5 s, sends `SIGKILL` to `steled`, restarts it, runs `torture-verify`; 500 cycles | every object's `sum` matches its `seq`; every object's `seq` is at least the last `ACK` seen for it; 0 corrupt objects |
| T-PC-020 | power cut, `-S always` | host script `tests/powercut/qemu_torture.py` starts QEMU with a QMP control socket, waits for `ACK` lines on the serial console, sends `system_reset` after a random 2 to 20 s, waits for boot, runs `torture-verify` over SSH; 200 cycles | as T-PC-010 |
| T-PC-021 | power cut, `-S group:50` | as T-PC-020 | every `sum` matches; per object, `seq` never goes backwards relative to the previous cycle's verified value; the recovered state is a prefix (no object is newer than one that was written later and acknowledged earlier) |

Status (2026-12-07, QNX 8.0 x86_64 under QEMU TCG, counts in D-74): T-PC-010 ran 238 + 96 cycles (200 951 + 70 075 ACKs), 0 failures. T-PC-020 ran 16 + 18 cycles and T-PC-021 16 + 17 cycles with `tests/powercut/qemu_torture.py`, 0 corrupt, lost or backwards objects. The implemented programs are `tests/conformance/torture.c` and `killtorture.sh`; the power cut is `SIGKILL` of the QEMU process, the oracle is kept on the host (D-73). Fewer cycles than the plan above. Not run: 500 and 200 cycles, KVM, a real power cut.

Notes:

- QEMU's `system_reset` resets the guest without a shutdown, which is the closest free simulation of a power cut. It does not tear sectors: data the guest wrote either reached the disk image or did not. Torn records are therefore covered by the host test T-PC-001, not by QEMU.
- Starting QEMU with a QMP socket may need running `qemu-system-x86_64` directly with the disk image that `mkqnximage` produced, if `mkqnximage --run` does not accept extra QEMU options (to be verified against SDP 8.0).
- Results describe Stele's journal only. They make no claim about the guest filesystem; the filesystem in use is named in the evidence log.

## 7. Priority demo

| Item | Value |
|---|---|
| ID | T-PRIO-001 |
| Programs | `demo/flood/flood` (priority 8, single thread, writes 4 096-byte `[n]` values to `/pps/demo/flood/bulk` as fast as it can); `demo/flood/gauge-pub` (priority 20, writes `kph:n:<v>` and `seq:n:<k>` to `/pps/demo/gauge/speed` every 10 ms); `demo/flood/gauge-sub` (priority 21, `?wait,delta,f=kph+seq`) |
| Run | 60 s with the flood running, after 10 s of warm-up |
| What `gauge-sub` counts | updates received, sequence gaps (missed updates), and updates whose arrival is more than 20 ms after the previous one, using its own `CLOCK_MONOTONIC` readings |
| Pass | 0 missed updates and 0 updates later than 20 ms, out of about 6 000 |
| Control run | the same with `gauge-pub` and `gauge-sub` at priority 8, to show that the priorities are what matters; reported as Stele's own counts for both runs |
| Caveats | under QEMU TCG, host scheduling dominates timing; the run conditions (KVM or TCG, host CPU count) are recorded with the result |

Status (2026-12-11, QNX 8.0 x86_64 under QEMU TCG, 8 host CPUs, 2 guest CPUs): run with `tests/conformance/run-prio.sh`, three interleaved rounds of prio, control and a no-flood run, with one and with two flood writers; logs and `results.csv` in [evidence/priority/](evidence/priority/). **The pass criteria were not met** (missed updates and updates later than 20 ms occurred in every set, including the run without a flood), and the priority run was not better than the control. Implemented differently from the table above: one program `demo/flood/gauge` (`pub` and `sub` modes, publisher at 20 and subscriber at 21, written values `kph` and `seq`), and `flood` takes a duration. The count of a second source is the publisher's own count and the final `seq` read back from the object; the journal or event stream was not used. Not run: KVM, hardware.

Retry (2026-12-12, same guest, QEMU TCG with `-icount shift=auto`, run by `qnx/trace-prio.sh`, 20 s of traffic, three rounds, a 3 s `tracelogger` capture in each run; [evidence/priority/icount/](evidence/priority/icount/README.md)): the prio run had 0 missed and 0 late in rounds 1 and 2 and 1 missed and 1 late in round 3, so the pass mark was met in 2 of 3 rounds. The control run was worse than the prio run in every round (3 to 5 missed, 2 to 3 late). The run without a flood was the worst in every round (about 200 missed), which is unexplained and was not tested further; the likely cause is how `-icount` handles an idle guest. In round 1 the traces show gauge threads getting a CPU within microseconds while the flood runs in the prio run and up to 5 ms later in the control run. The result is for virtual time under `-icount`, not for real time. KVM and hardware are still not run, and priority inheritance in `steled` was not isolated by this demo.

This test measures how Stele's own programs behave. It is not a benchmark of QNX, and no comparison with other systems is made or published.

## 8. Fuzzing

Nine libFuzzer targets in `tests/fuzz/`. The first four rows are the targets of the original plan (T-FZ-001 to T-FZ-004); the harness names differ from the plan's names and two plan targets share a harness.

| ID | Harness (`make fuzz-run T=...`) | Input | What it checks |
|---|---|---|---|
| T-FZ-001 | `fuzz_attr` (`T=attr`; plan name `fuzz_write_parser`) | arbitrary bytes as a `write()` payload and, line by line, as single lines | every encoding and qualifier form (`[n]`, `[-n]`, `[i]`, `[-i]`, `[n,-i]`), `@object` lines, deletions, limits; a line that parses renders to text that parses to the same line; a parsed write survives the journal record encoder and decoder; item-set arithmetic is idempotent |
| T-FZ-002 | `fuzz_opts` (`T=opts`; plan name `fuzz_open_opts`) | the text after the `?` of an open path, then NUL-separated attribute lines | `stele_parse_opts`, the same text behind `f=`, `stele_split_open_path`, `stele_parse_int`; options that fail leave nothing allocated |
| T-FZ-004 | `fuzz_opts` (plan name `fuzz_filter`) | the same bytes as a `?f=` filter and as a batch of attribute changes | `stele_filter_parse`, `stele_filter_match` (integer and text comparison, deletions) |
| T-FZ-003 | `fuzz_journal` (`T=journal`; plan name `fuzz_journal_recover`) | a mode byte and a file image; see below | recovery of journals and snapshots, including images with valid CRCs |
| T-FZ-005 | `fuzz_tree` (`T=tree`) | an op script (opcode bytes, paths from a small pool or raw bytes) | the object tree: mkdir, rmdir, create, unlink, write (merge, delete, item sets), truncate, nopersist, open with options (`delta`, `.all`, `opens`, `f=`, `notify=`, `backlog=`), reads of the delta queues, close, with small limits and a journal hook that can fail. A failed call must leave the object unchanged; every object's full rendering must parse as a write; node counters and queued-byte counters must match a walk |
| T-FZ-006 | `fuzz_replay` (`T=replay`) | a selector byte and an input | the `.stelerec` loader (and a dry and in-tree replay of what loads), the header and line parsers, the JSON reader, the event-stream converter, the delta-stream converter, the journal reader of `stele-replay -j` |
| T-FZ-007 | `fuzz_mqtt` (`T=mqtt`) | bytes as a stream of MQTT packets | decoder bounds, the re-encode and prefix checks |
| T-FZ-008 | `fuzz_bridge_config`, `fuzz_bridge_json` | bridge configuration text and events specs; the `json` payload mode | parsers and path matchers |
| T-FZ-009 | `fuzz_bridge_stream` | arbitrary bytes from the broker after a valid CONNACK, inbound writes enabled | the whole bridge against the in-memory tree |
| T-FZ-021 | `fuzz_pps` (`T=pps`) | a parser selector byte and PPS or JSON text | libstelepps: parse, walk with every getter, re-encode as JSON and PPS, decode again; the second encoding must equal the first (results in [LIBPPS.md](LIBPPS.md)) |

IDs T-FZ-005 to T-FZ-009 were added by Stele (the plan listed four targets and the MQTT decoder "if time allows"). T-FZ-011 to T-FZ-019 are the host tests that run each target's seeds and regression inputs under `make test` and `make asan` (`tests/host/test_fz_*.c`); T-FZ-020 is the deterministic regression test of the first finding (D-101).

### The journal harness

Flipping bytes in a file with CRC32 on every record stops at the first record, so the plain approach only reaches the rejection paths. `fuzz_journal` takes a mode byte and an image and, depending on mode bits, repairs the image before recovery: header CRC, record CRCs, the sequence numbers (renumbered to have no gaps), and for a snapshot the counts, the trailer and the body CRC. The repair is optional per input, so inputs that keep a wrong CRC still test rejection. The image is used as a journal, as a snapshot, as the records of a journal over a valid snapshot, or as a snapshot plus the records of a matching journal. Recovery with `-R` is selected by a bit. With another bit the recovered tree is compared with the tree recovered from what recovery left behind (the second recovery must succeed with the same objects). The mutation is the stock libFuzzer one on the image; there is no custom mutator. `tests/fuzz/mkseeds.c` writes the seed journals and snapshots from a real run on the in-memory file system (`make fuzz-seeds`).

### Running

- `make fuzz` builds all targets into `build/fuzz/` with `clang -fsanitize=fuzzer,address,undefined` (each target is compiled from source in one step, so `fuzzer-no-link` was not needed). Without clang and libFuzzer it prints that and skips.
- `make fuzz-run T=<name> SECONDS=<n>` runs one target. The generated corpus and crash files go to `/tmp/stele-fuzz/` (`FUZZ_WORK=`), the committed seeds in `tests/fuzz/corpus/<name>/` and the dictionary `tests/fuzz/dict/<name>.dict` are used, with `-rss_limit_mb=2048`, a per-target `-max_len` (see the Makefile) and `-timeout=10` (`FUZZ_TIMEOUT=`). `FUZZ_ARGS=` adds libFuzzer options.
- `make fuzz-check` replays the committed seeds and the files of `tests/fuzz/regress/<name>/` once under the fuzz build.
- Dictionaries hold the tokens `@`, `:n:`, `:b:`, `:json:`, `[n]`, `[-i]`, `wait`, `delta`, `f=`, `SREC`, `STELEJNL` and the format-specific ones. AFL++ can run the same entry points; that was not tried.
- Every finding becomes a regression input in `tests/fuzz/regress/<name>/`, a deterministic test and a DECISIONS entry. A finding is never silenced by weakening the harness; harness mistakes that were found and fixed during the work are listed in the results.

### Results

Counts, logs and what was not fuzzed: [evidence/fuzz/SUMMARY.md](evidence/fuzz/SUMMARY.md). The raw (trimmed) libFuzzer logs are `docs/evidence/fuzz/<target>.log`.

## 9. Limits, security, bridge and tools

| ID | Test |
|---|---|
| T-LIM-001 | the 4 097th object fails with `ENOSPC`; `lim` event emitted |
| T-LIM-002 | depth 17 fails with `ENAMETOOLONG` |
| T-LIM-003 | 256-byte names fail with `ENAMETOOLONG` |
| T-LIM-004 | a subscriber that never reads is purged at its backlog; the writer is never blocked |
| T-LIM-005 | the 257th attribute fails with `ENOSPC` |
| T-LIM-006 | a 32 KiB + 1 value fails with `EFBIG` |
| T-LIM-007 | a write that would make the object exceed 64 KiB fails with `EFBIG` |
| T-LIM-008 | object data never exceeds `mem`; writes beyond it fail with `ENOSPC` |
| T-LIM-009 | the 201st open of one object fails with `ENFILE` |
| T-LIM-010 | OCB and group limits |
| T-SEC-001 | `steled` runs with uid and gid 450 after start-up |
| T-SEC-002 | `steled` holds only the abilities listed in ARCHITECTURE §8 (checked with the 8.0 tool that lists process abilities, to be verified against SDP 8.0) |
| T-SEC-003 | `qnx/secpol/stele.secpol` compiles with `secpolcompile`; `steled` starts under `stele_t` |
| T-SEC-004 | mode bits are enforced: a `0640` object owned by another user cannot be written by a third user |
| T-SEC-005 | the boot script starts `steled` and restarts it after `kill -9` |
| T-SEC-006 | (Stele) a non-root user cannot attach a path (`resmgr_attach` fails with `EPERM`) |
| T-SEC-007 | (Stele) under the policy, root outside `stele_t` cannot attach a path |
| T-SEC-008 | (Stele) `/var/stele` is `drwx------` owned by 450:450 and another user cannot list it |
| T-SEC-009 | (Stele) another user cannot signal `steled` |
| T-BRG-001 | a change publishes a retained message on the state topic |
| T-BRG-002 | QoS 0 publishing |
| T-BRG-003 | QoS 1 publishing with PUBACK and a 16-message window |
| T-BRG-004 | attribute deletion publishes a zero-length retained payload |
| T-BRG-005 | allowlisted inbound message writes to `/pps` |
| T-BRG-006 | non-allowlisted inbound message is rejected and counted |
| T-BRG-007 | broker restart: backoff schedule followed, reconnect succeeds |
| T-BRG-008 | after reconnect, every exported attribute is republished |
| T-BRG-009 | loop prevention: no message is re-imported; the config loader rejects exported and inbound overlap |
| T-BRG-010 | keep alive: PINGREQ sent when idle; a silent broker causes reconnect |
| T-BRG-011 | packet codec unit tests: remaining-length edge cases (127, 128, 16 383, 16 384, 2 097 151, 2 097 152, maximum), malformed lengths rejected (host) |
| T-BRG-020 | QPP: value file created with `?datatype=double,text` for an `:n:` attribute (see QPP-U and QPP-I below) |
| T-BRG-021 | QPP: value updates appear in the value file (see QPP-U and QPP-I below) |
| T-BRG-022 | QPP: a later non-numeric value is counted as a type conflict (see QPP-U and QPP-I below) |
| T-BRG-023 | QPP: `::` attributes become `string` files (see QPP-U and QPP-I below) |
| T-BRG-024 | QPP: deletion behaviour as documented in BRIDGES §4.2 (see QPP-U and QPP-I below) |

Host status (2026-12-07): T-BRG-001 to T-BRG-011 are implemented in `tests/bridge/` and pass against an in-process fake broker with a virtual clock (`tests/support/fakebroker.c`). The QPP tests are implemented under their own IDs, not T-BRG-020 to T-BRG-024: QPP-U1 to U4 (host, `tests/bridge/test_brg_qpp.c`, 9 TAP tests, against a labelled fake QPP) and QPP-I1 to I7 (QNX guest, `tests/conformance/qpp.sh`, against a real QPP 1.1.0, 8 of 8, [qpp-mirror-guest.tap](evidence/qpp/qpp-mirror-guest.tap)). Mapping: T-BRG-020 and 021 are U1, I1; 022 is U2, I5; 023 is U2, I1; 024 is U4e, I4. See [design/qpp-mirror.md](design/qpp-mirror.md) section 4 and D-110. Stele added T-BRG-012 to T-BRG-019, T-BRG-030 and T-BRG-031 for behaviour the table does not cover, and T-BRG-032 (real Mosquitto, `tests/py/test_bridge_mosquitto.py`, 19 checks; TAP SKIP when no `mosquitto`, `mosquitto_sub` and `mosquitto_pub` binaries are found); see [DECISIONS.md](DECISIONS.md) D-30.

Target status (2026-12-07, Day 4): T-LIM-001 to T-LIM-010 run with `tests/conformance/lim.sh` (10 of 10, [lim-day4.tap](evidence/target/lim-day4.tap); Phase H rerun [lim-final.tap](evidence/target/lim-final.tap), 10 of 10). T-SEC-001, T-SEC-002 and T-SEC-005 run with `qnx/stele-check.sh` on baked images; T-SEC-003, T-SEC-004 and T-SEC-006 to T-SEC-009 run with `tests/conformance/sec.sh`. Without a policy: [boot-check-nopolicy.tap](evidence/image/boot-check-nopolicy.tap) and [sec-nopolicy.tap](evidence/secpol/sec-nopolicy.tap). With the compiled policy loaded (`secure` image, D-77): [boot-check-secure.tap](evidence/image/boot-check-secure.tap), [sec-secure.tap](evidence/secpol/sec-secure.tap) (7 of 7), [secpol dump](evidence/secpol/secpol-dump-secure.log). T-SEC-002 lists the unprivileged default abilities under a policy (D-78). T-BRG-001 to T-BRG-008 run on the guest with `tests/conformance/brg_target.py` against `tests/support/minibroker.py`, a test broker written for this purpose, **not Mosquitto** (8 of 8, [brg-day4.tap](evidence/bridge/brg-day4.tap), packet log beside it; D-85, D-86). T-BRG-009 to T-BRG-019 were not run on the target.

Phase H (2026-12-07), Stele-added bridge tests: T-BRG-033 (`stele-bridge -e` sends the `br` and `map` events; D-91) and T-BRG-034 (one directory with an exported object and an inbound object; D-92). Both run on the host (`tests/py/test_bridge_events.py`, `tests/bridge/`) and on the guest with `brg_target.py` (T-BRG-001 to 008, 033, 034: 10 of 10, [brg-final.tap](evidence/bridge/brg-final.tap), packet log beside it; test broker, **not Mosquitto**). T-OPT-001 and T-OPT-002 (D-93) run on the host (`tests/unit/test_delta.c`) and on the guest in `run.sh`; the final full run is [conformance-final.tap](evidence/target/conformance-final.tap), 84 of 84.

Phase I1 (2026-12-07), real broker: Mosquitto 2.0.21 (`mosquitto -h`: `mosquitto version 2.0.21`, Debian package 2.0.21-1) runs from `tests/support/mosquitto-test.conf`. **Host:** `tests/py/test_bridge_mosquitto.py` (T-BRG-032) runs the real `stele-bridge` over plain files against it: CONNECT (MQTT 3.1.1, clean session, keep alive), subscription to `set/#`, retained state and the `online` availability topic as a new `mosquitto_sub` receives them, QoS 1 with retain flag and packet id and the PUBACK, a change, a deletion as a zero-length retained message, inbound allowlisted QoS 1 writes with `mosquitto_pub` and rejected ones, broker stop and start with resync, and SIGTERM giving `offline`: 19 of 19 ([brg-mosquitto-host.tap](evidence/bridge/brg-mosquitto-host.tap), broker logs and the `mosquitto_sub` capture beside it). **Target:** `tests/conformance/brg_target.py --broker mosquitto --long` runs T-BRG-001 to 008, 033 and 034 on the guest against the same Mosquitto on the host (guest to 10.0.2.2:1883): 10 of 10 ([brg-mosquitto-target.tap](evidence/bridge/brg-mosquitto-target.tap), [brg-mosquitto-target.log](evidence/bridge/brg-mosquitto-target.log) with the broker's packet log, the `mosquitto_sub -v` messages and the bridge log of every test). What is observed independently of Stele: Mosquitto's own packet log (CONNECT fields, QoS, retain flag, packet ids, PUBACK) and a `mosquitto_sub -v` observer; after each state test a new `mosquitto_sub` must receive exactly the retained state worked out from the log. Two limits: with real Mosquitto the QoS 1 window of T-BRG-003 is shown by stopping the broker process (SIGSTOP) and reading the bridge's own `inflight=16` counter, because a stopped broker logs nothing; and the backoff schedule of T-BRG-007 is still timed with a listener that accepts and closes (a stopped Mosquitto refuses connections, which the host cannot time), followed by a real Mosquitto start and a resync check. Unverified: other brokers, TLS, MQTT 5, user name and password (D-95 to D-97).

Host status (2026-12-07): T-INS-001 and T-INS-002 are implemented in `tests/events/test_events.c` and `tests/py/test_events_schema.py` (an independent schema written from INSPECTOR-UI.md, Python standard library only). Stele added T-INS-020 to T-INS-023 for the tree hook, the sinks and spec parser, cutting and splitting, and the OCB life cycle. T-INS-003, 004 and 005 (and the server half of 010) are Python tests in `tests/py/test_inspect_server.py`, which `make test` runs. T-INS-006 to 009 are headless-browser tests in `tests/ui/test_inspector_ui.py`, run by `make ui-test` (separate from `make test`; they print TAP SKIP when Playwright or Chrome is missing). Stele added server tests for the page, modules, fonts and file replay. T-INS-010 is implemented in `tests/replay/test_replay.c` and `tests/py/test_sample_data.py`.

Host status (2026-12-07): T-RPL-006 is implemented as specified (host). T-RPL-001 to T-RPL-005 are implemented as host variants against the in-process core (`tests/replay/test_replay.c`); the QEMU runs remain to be done. Journal conversion is covered by the Stele-added T-RPL-020 (host). See [DECISIONS.md](DECISIONS.md) D-39. Stele also added T-SIM-001 to T-SIM-005 for the `stele-sim` host simulator and T-DAT-001 for the committed sample recording `tests/data/hvac-session.stelerec`.

Target status (2026-12-07, Day 4): T-RPL-001 to T-RPL-005 run against a real `/pps` on the guest with `tests/conformance/rpl.sh` (5 of 5, [rpl-day4.tap](evidence/target/rpl-day4.tap)): record with `stele-replay -r`, replay at `-s 1`, `-s 4` and `-s 0`, `--remap`, and `-n`. Phase H (D-90): the replay now creates missing target directories, and T-RPL-007 (Stele-added, host and guest) checks it, 6 of 6 on the guest ([rpl-final.tap](evidence/target/rpl-final.tap), earlier run [rpl-phaseh.tap](evidence/target/rpl-phaseh.tap)).

`T-RPL-*` and `T-INS-*` are listed in [INSPECTOR-UI.md](INSPECTOR-UI.md) §10.

## 10. Soak

| Item | Value |
|---|---|
| ID | T-SOAK-001 |
| Duration | 8 hours (overnight Dec 10 to 11) |
| Load | HVAC and media demos running; `flood` at a capped 200 writes per second; `stele-bridge` publishing to Mosquitto on the host; a churn script creating and deleting 100 objects per minute; `stele-replay` looping a recording; one subscriber per object type, some never reading (to exercise purges) |
| Observed | `steled` exit status (must stay running), errors in the system log, `steled` resident memory from `pidin` every 5 minutes, journal size and compaction count from `j` and `cp` events, bridge counters |
| Pass | no `steled` exit; 0 unexpected errors; resident memory flat after the first hour (within 5 %); journal size stays below 4 MiB plus one compaction's worth |

**Status.** Not run as planned. Three shorter runs exist, all without the bridge and demo apps, on QNX 8.0 under QEMU software emulation (guest) and on Linux (host core in-process):

- 3 hours, [docs/evidence/soak/](evidence/soak/SOAK-RESULT.md): 0 write errors, 0 events lost, but the memory spread after the first hour was 21.37 % (guest) and 5.01 % (host) against the 5 % limit. Not a pass. The cause is explained in D-109: the figure follows the thread count of the resource manager pool (about 267 KiB per thread); after removing the thread term the drift is 0.55 %. The old run stays as it is.
- 1 hour, [docs/evidence/soak-1h/](evidence/soak-1h/SOAK-RESULT.md): guest 981,747 acknowledged writes, 0 write errors, 0 events lost, live state check PASS. Under the settled memory rule (warm-up, usual thread count, limit 5 %) spread 0.00 % and drift 0.00 %. The peak was a thread burst, 13,348 KiB at 9 threads, reported and not judged. The 1 hour run cannot evaluate the "after the first hour" rule.
- 3 hours with the D-109 fixed pool and 128 KiB stacks, [docs/evidence/soak-3h-v2/](evidence/soak-3h-v2/SOAK-RESULT.md): finished 2026-12-12T06:09:38Z. The guest acknowledged 3,034,492 writes and the host 3,876,400; both had 0 write errors, 0 read and subscriber errors and 0 events lost, recorded no anomalies and exited 0. Live verification passed with 54 objects and 299 attributes in both variants; host verification after orderly stop and recovery also passed. Guest memory stayed at 13,668 KiB MAP_PRIVATE and 19 threads in every sample, with settled spread 0.00 %, drift 0.00 % and residual slope 0.00 KiB per hour. Memory remained 13,668 KiB across the second compaction at 3,360 s, so the old 64 KiB step at 7 threads did not reappear. Host resident memory started at 2,136 KiB and ended at 2,344 KiB (maximum 2,404 KiB); settled spread was 0.67 % and drift 0.50 %. Its thread-corrected residual drift was +20 KiB (0.86 %) and slope +9.73 KiB per hour ([analysis-new-run.txt](evidence/soak-3h-v2/analysis-new-run.txt)).

None of these runs is the 8 hour plan or a soak on hardware. The guest memory figure is MAP_PRIVATE, not `pidin` RSS.

## 11. Reporting rules

These rules follow the QNX licence restriction on publishing evaluations or comparisons of QNX-provided software, as clarified by the hackathon organisers: entrants may publish results about their own software, including counts from their own test suites and fault-injection runs.

| Allowed (example wording, not results) | Not allowed |
|---|---|
| "500 `kill -9` cycles, 0 corrupt objects, 0 lost acknowledged writes" | timing tables of QNX services or the QNX kernel |
| "200 power-cut cycles in `always` mode, 0 corrupt objects" | "Stele versus PPS" or "QNX versus Linux" comparisons of any kind |
| "4 fuzz targets, 4 hours, 1.2 billion executions, 0 crashes" | benchmarks of QNX filesystems or networking |
| "6 000 gauge updates, 0 missed, 0 later than 20 ms" (Stele's own demo programs, with run conditions) | claims about QNX behaviour derived from Stele measurements |
| "112 of 118 conformance tests pass; 6 listed as deviations" | functional evaluations of QNX components |

Every published number links to the raw log in `docs/evidence/` from which it was counted.

## 12. Pass criteria and requirement coverage

| Suite | Pass criterion for submission |
|---|---|
| Unit | 100 % pass under `make test` and `make asan` |
| Conformance | 100 % of implemented tests pass on QEMU x86_64; any test that cannot pass becomes a documented deviation with its row updated |
| Persistence (host) | 100 % pass |
| Torture | NFR-01 to NFR-04 met |
| Fuzz | NFR-05 met |
| Priority | NFR-06 met, or the result is published with its conditions and the claim is withdrawn from the video |
| Soak | NFR-08 met; if the soak cannot complete before Dec 11, the README says how long it ran |

| Requirement | Tests |
|---|---|
| FR-01 to FR-03 | T-OBJ-001 to T-OBJ-004 |
| FR-04 to FR-07 | T-WR-001 to T-WR-007, T-RD-001 |
| FR-08, FR-09 | T-RD-002, T-WAIT-001 to T-WAIT-006 |
| FR-10 to FR-12 | T-DELTA-001 to T-DELTA-008, T-OPT-004, T-LIM-004 |
| FR-13 to FR-16 | T-OBJ-005, T-ALL-*, T-NTF-*, T-OPT-001, T-OPT-002 |
| FR-17 to FR-19 | T-FLT-*, T-QUAL-* |
| FR-20 | T-ION-* |
| FR-21, FR-22 | T-OBJ-006 to T-OBJ-010, T-OPT-010 |
| FR-30 to FR-35 | T-PER-*, T-PC-001 |
| FR-40 to FR-44 | T-SEC-*, T-LIM-* |
| FR-50 to FR-53 | T-BRG-* |
| FR-54 to FR-56 | T-RPL-*, T-INS-* |
| NFR-01 to NFR-04 | T-PC-010, T-PC-020, T-PC-021, T-PC-001 |
| NFR-05 | T-FZ-001 to T-FZ-004 |
| NFR-06 | T-PRIO-001 |
| NFR-08 | T-SOAK-001 |
