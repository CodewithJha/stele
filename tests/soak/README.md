# tests/soak

The soak harness for T-SOAK-001 ([docs/TESTING.md](../../docs/TESTING.md) §10). It is not part of `make test`; only `tests/py/test_soak.py` (harness self-checks, T-SOAK-010 to 017, about 10 s) is.

| File | What it does |
|---|---|
| `soak.c` | The workload and the sampler (one program, many threads). |
| `be_fs.c` | Backend `fs`: POSIX calls on a mounted `steled` (`/pps` on the QNX guest). |
| `be_core.c` | Backend `core`: the portable core in the same process (the host variant). |
| `model.c` | Final verification: builds a model from the write log only and compares every object and directory. |
| `sample.c` | Process figures and disk sizes for the CSV. |
| `guest-soak.sh` | Runs inside the guest: finds `steled`, runs the driver, collects the end-of-run files. |
| `run-soak.sh` | Start it detached: builds, boots a guest image from scratch, runs guest and host soak in parallel, writes `SOAK-RESULT.md`, removes its temporary files and stops QEMU. |
| `mkresult.py` | Generates `SOAK-RESULT.md` from the CSVs and summaries. |
| `memory-analysis.py` | Fits `rss_kb = base + k * threads` to a soak CSV and reports k and the drift and slope of the residual (`mkresult.py` uses it). Example: `tests/soak/memory-analysis.py docs/evidence/soak/guest-soak.csv`. |

```sh
make host                       # build/host/bin/soak
build/host/bin/soak --backend core --persist /tmp/p --duration 60 --sample 5 --compact-every 20
SOAK_HOURS=3 setsid nohup tests/soak/run-soak.sh > docs/evidence/soak/run.log 2>&1 < /dev/null &
```

## Workload

Under `/soak`: four publishers (8 objects each, 1 to 3 attributes per write, `a7` is written with `[n]`; they call `fsync()` every write, every 10th, every 100th or never); a reader per publisher that checks that no attribute is older than a write already acknowledged; a subscriber per publisher directory (`.all?wait,delta`); the gauge writer (100 Hz) with a `?wait,delta` subscriber that counts sequence gaps as events lost; the flood writer (200 per second, non-persistent attributes) with a subscriber that never reads, so its queue is purged; a churn thread (100 creates and 100 deletes per minute, at most 20 live objects); on the core backend a persist-tick thread and an explicit compaction every `--compact-every` seconds. On the guest, compaction runs only when steled's own triggers fire (4 MiB or 65 536 records), because no client can ask for one.

## Model and bounds

Each acknowledged write, create and delete is appended to a write log after the call returned. The final pass reads that log into a model (separate code in `model.c`, no shared state with the workers) and compares every object and attribute, and the directory listings. The core backend does it twice: live, and after an orderly stop and recovery from the files (non-persistent attributes are then expected to be gone). The gauge and flood objects are logged once, at the end, with their last acknowledged value. The log is capped (`--wlog-cap-mb`; at the cap the run stops and says so), the CSV has one row per sample, the anomaly file keeps 200 lines, the journal is bounded by compaction. Extra disk use of a full run: the guest image (about 160 MB, deleted at the end), a host write log of tens of MB, small CSVs.

## CSV columns

`elapsed_s, rss_kb, fds, threads, journal_bytes, snapshot_bytes, persist_dir_bytes, compactions, acked_writes, write_errors, read_errors, events_lost, sub_reads, object_reads, wlog_bytes`. For the guest, `rss_kb` is the process manager's MAP_PRIVATE byte count for `steled` (divided by 1024), `fds` its connection count, `threads` its thread count (`DCMD_PROC_INFO` on `/proc/<pid>/as`). For the host they are the driver's own `VmRSS`, descriptors and threads (there is no separate server process). `compactions` is the change of the snapshot generation (guest) or the core's counter (host).

## Recorded three-hour run

The D-109 fixed-pool, 128 KiB-stack run is in [docs/evidence/soak-3h-v2/](../../docs/evidence/soak-3h-v2/SOAK-RESULT.md). It ran for 10,800 s, not the full eight-hour plan, on a QEMU guest and the Linux host without the bridge or demo apps. Both variants exited 0, recorded no anomalies and had 0 write errors and 0 events lost. Guest MAP_PRIVATE memory was 13,668 KiB at start and end, with settled spread and drift of 0.00 %. Host resident memory was 2,136 KiB at start and 2,344 KiB at end; settled spread was 0.67 % and drift 0.50 %. The guest figure is MAP_PRIVATE, not `pidin` RSS.

Reproduce the saved [memory analysis](../../docs/evidence/soak-3h-v2/analysis-new-run.txt) with:

```sh
python3 tests/soak/memory-analysis.py \
  docs/evidence/soak-3h-v2/guest-soak.csv \
  docs/evidence/soak-3h-v2/host-soak.csv
```
