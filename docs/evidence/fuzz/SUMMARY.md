# Fuzz campaign summary (Phase I2)

Counts from Stele's own fuzz targets on a Linux host (8 cores, clang 19.1.7, libFuzzer with AddressSanitizer and UndefinedBehaviorSanitizer, `-rss_limit_mb=2048`). Nothing here is a statement about QNX software. Raw trimmed logs: one `<target>.log` per target in this directory. Date of the run: 2026-12-08 (UTC); the work started 2026-12-07 in the project's calendar.

Eight targets ran at the same time (one process each) for 30 minutes (mqtt, bridge_config, bridge_json, bridge_stream), 45 minutes (attr, opts, tree, replay) or 60 minutes (journal), after 25 to 90 second smoke runs while the harnesses were written. Executions are the sum of libFuzzer's `number_of_executed_units` over the segments of a target. cov and ft are libFuzzer's final coverage counters (edges and features, of the whole instrumented binary).

| Target | Executions | Minutes | exec/s (mean) | Segments | cov | ft | Corpus after `-merge=1` (files / bytes) | Findings in the timed run |
|---|---|---|---|---|---|---|---|---|
| fuzz_attr | 49,826,995 | 45.0 | 18441 | 2 | 324 | 1758 | 429 / 71834 | 0 |
| fuzz_opts | 37,105,074 | 45.0 | 13727 | 2 | 382 | 2059 | 764 / 51985 | 0 |
| fuzz_tree | 18,818,256 | 45.0 | 6962 | 2 | 1100 | 7540 | 1853 / 739359 | 0 |
| fuzz_journal | 17,270,088 | 60.0 | 4795 | 2 | 1100 | 3941 | 256 / 120307 | 0 |
| fuzz_replay | 8,674,682 | 45.0 | 3209 | 2 | 957 | 5759 | 1616 / 1249482 | 0 |
| fuzz_mqtt | 28,917,163 | 30.2 | 15976 | 1 | 208 | 1112 | 314 / 38583 | 0 |
| fuzz_bridge_config | 101,143,483 | 30.0 | 56128 | 2 | 441 | 1529 | 507 / 59420 | 0 |
| fuzz_bridge_json | 88,235,678 | 30.0 | 48965 | 2 | 236 | 1166 | 512 / 22491 | 0 |
| fuzz_bridge_stream | 1,713,639 | 30.2 | 946 | 1 | 981 | 2587 | 281 / 92370 | 0 |
| total | 351,705,058 | 360.7 (sum over targets) | | | | | | 0 |

## Findings

| # | Found by | What | Root cause and fix | Regression |
|---|---|---|---|---|
| 1 | fuzz_journal, smoke run before the timed campaign | UBSan: `memcpy` with a NULL destination in `rd_at()` (journal.c) when a record with a valid CRC has an empty payload | `rd_at()` now returns at once for a zero length (D-101) | `tests/fuzz/regress/journal/zero-length-record-null-memcpy`, T-FZ-020 (aborts under `make asan` without the fix, passes with it) |

Crashes, leaks, timeouts and sanitizer reports in the timed runs: 0 (after the fix above, which was in the binaries used). Findings 1 found, 1 fixed. Because the fix was already in place, the timed runs of fuzz_journal (60 minutes, 17,270,088 executions) are the confirmation run for it.

## Things that were not findings

- **Harness mistakes found during bring-up (all in `tests/fuzz/`, none in Stele):** `memcpy` of a NULL pointer with length 0 in fuzz_opts; an `_opens::` line (read-only, rendered for `?opens` descriptors) fed back to the write parser in fuzz_tree; a double parse that leaked in fuzz_tree; a wake list used after the descriptor was closed in fuzz_tree; the replay target context not freed in fuzz_replay; a call of `stele_filter_match()` with a NULL filter (callers check for NULL first, see delta.c); and a recovery comparison that depended on the sibling order of a directory (a compaction writes subdirectories first, so the order is not kept; the comparison now sorts by name).
- **Machine stalls.** Seven of the nine targets (those that were running at that time) were stopped by libFuzzer's `timeout` alarm at about the same moment, after 21 minutes, with "working on the last Unit for 31 to 32 seconds". Every such input ran in 30 ms when replayed. An earlier launch had shown the same thing (all eight stopped together at 13 s with `-timeout=10`, which is why the campaign uses `FUZZ_TIMEOUT=30`); that launch was discarded. The tool that ran the commands also reported that the machine "was not scheduled" for 1 to 5 minutes in some waits, and `slowest_unit_time_sec: 291` appears in the logs of fuzz_journal and fuzz_bridge_stream. I take these as pauses of the host or virtual machine, not as Stele hangs; I could not verify the cause. The supervisor script restarted a segment on the same corpus when the timeout input did not reproduce in 10 s (the "Segments" column counts the restarts; time lost to the stalls is included in the minutes). No input that reproduced a timeout was seen.
- An earlier launch in which the background processes were stopped when the starting command returned (exit code 72) was discarded; its logs and corpora are not in the numbers.

## Corpora

Committed seeds (hand-made or written by `tests/fuzz/mkseeds.c` from a real run): `tests/fuzz/corpus/<target>/`, 76 files and 18.6 KB in total (journal: 9 files, 6.8 KB). Generated corpora stayed in /tmp/stele-fuzz (125 MB at the end, deleted afterwards). Minimised with `-merge=1` on top of the seeds they come to the sizes in the table; fuzz_tree and fuzz_replay stay above the 200 KB limit set for committed corpora, and none of the merged corpora were committed (the hand-made seeds are the corpus in the repository; the generated ones can be regenerated by `make fuzz-run`).

## What was NOT fuzzed

- `src/events.c` and `src/events_sink.c` (the INSPECTOR-UI event serialiser and its sinks): only exercised as a side effect of other targets, no target of its own.
- The QNX resource manager layer (`src/qnx/`), which cannot be built on this host, and everything that needs a mounted `/pps`: `stele-replay` POSIX target and record mode, `pps_posix.c`, `net_tcp.c` (sockets).
- `stele-sim`, `stele-inspect` (its HTTP and WebSocket server and the browser UI) and the Python tools.
- The bridge outbound path (PPS to MQTT) beyond what `fuzz_bridge_stream` drives, and the MQTT encoder beyond the round trip in `fuzz_mqtt`.
- Compaction and the write path of the journal under fault injection: covered by T-PC and T-PER tests, not by a fuzz target. `fuzz_journal` covers only recovery and the first compaction that recovery itself triggers.
- Multi-threading: every target is single threaded; the locking of the QNX layer is not tested.
- Long inputs: `-max_len` is 512 bytes to 8 KiB per target (see the Makefile). Values near the 32 KiB value limit and the 128 KiB record limit are only reached by the seeds and by the unit tests.
- AFL++ was not run, and no run was longer than 60 minutes; coverage was still growing slowly in some targets (see the last status lines in the logs), so 0 findings is not a proof of absence.
- The campaign ran once, with one random seed per target.
