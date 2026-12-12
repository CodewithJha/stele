# Priority demo (T-PRIO-001) under QEMU `-icount shift=auto`, with kernel traces

Run on 2026-12-12 by `qnx/trace-prio.sh`. QNX 8.0.0 x86_64 guest, QEMU 10.0.13, TCG with `-icount shift=auto` (virtual time follows executed instructions), 2 guest CPUs, 8 host CPUs, no KVM (`host.txt`). Each round boots a fresh image and runs the three modes of `tests/conformance/prio.sh` one after the other. Shorter than the 2026-12-11 runs: 20 s of gauge traffic (2000 updates at 100 per second) after 5 s of flood warm-up. Inside each run a 3 s `tracelogger -F2` capture is taken while the gauge is running.

| Mode | Flood | Publisher / subscriber |
|---|---|---|
| prio | 8 | 20 / 21 |
| control | 8 | 8 / 8 |
| quiet | none | 20 / 21 |

## Results (gauge counts, 2000 updates per run)

| Round | prio missed / late / max gap | control missed / late / max gap | quiet missed / late / max gap |
|---|---|---|---|
| 1 | 0 / 0 / 19.3 ms | 4 / 3 / 56.4 ms | 193 / 160 / 483.5 ms |
| 2 | 0 / 0 / 14.1 ms | 3 / 2 / 76.5 ms | 217 / 174 / 472.8 ms |
| 3 | 1 / 1 / 26.1 ms | 5 / 2 / 153.8 ms | 200 / 175 / 389.4 ms |

"Late" means more than 20 ms between two arrivals. The pass mark is 0 missed and 0 late.

- The pass mark was met in rounds 1 and 2 and **not** in round 3 (1 missed, 1 late). Over the three rounds it is 2 of 3. Three rounds are too few to give a rate.
- In all three rounds the control run (everything at priority 8) is worse than the prio run, in missed updates, late updates and maximum gap. On 2026-12-11 under plain TCG the prio run was no better than the control.
- The **quiet** run, with no flood, is the worst of the three in every round. This is unexplained. In the trace the gauge threads' READY to RUNNING times are short in all three modes (see `round1/*.trace-summary.txt`), so the lateness is not scheduling delay inside the guest. A likely cause is how `-icount` treats an idle guest (the virtual clock is advanced when both CPUs idle, and the flood keeps them busy), but this was not tested. Until it is, the prio-versus-control difference is shown only for a guest that is busy, and the quiet run is not a clean reference for the guest's own jitter.
- Under `-icount` the guest's CLOCK_MONOTONIC is virtual time, so these numbers describe the guest's scheduling in virtual time, not a real-time deadline on hardware. KVM and hardware were not run.

## Trace

`round1/prio.kev` and `round1/control.kev` are the raw traces (about 4 MB each). The other `.kev` files were not kept. Decode: `traceprinter -f prio.kev -p 'e:%06e t:%014t CPU:%02C %-16Z:%-18z'`. `qnx/trace-prio-summary.py` makes the `*.trace-summary.txt` files: for each gauge process and the flood process, the time from THREADY to THRUNNING of a thread, plus four sample places where a gauge thread became ready while a flood thread was on a CPU. The pids are in `round1/*.run.txt`; `290837` is `steled`.

Round 1 (microseconds from READY to RUNNING):

| Mode | gauge pid | median | p99 | max |
|---|---|---|---|---|
| prio | publisher or subscriber (790555) | 10 | 64 | 888 |
| prio | the other (802844) | 12 | 194 | 809 |
| control | 1294363 | 65 | 1127 | 4074 |
| control | 1306652 | 148 | 1186 | 5026 |

In the prio trace a gauge thread that becomes READY while the flood is running gets a CPU within 2 to 20 us (for example e:007239 to e:007242). In the control trace the same threads wait longer, up to 5 ms. The trace does not label which gauge pid is the publisher; the thread priorities were set by `gauge` with `sched_setscheduler()` and are not decoded here. This shows the effect of the priorities in the guest. It does not show that `PTHREAD_PRIO_INHERIT` inside `steled` was used, because the capture has no priority-inversion case: priority inheritance was not isolated.

## Files

`host.txt` run conditions. Per round: `run.log` (driver log), `build.log` (round 1 and 2 and 3 each have one in their folder), `MODE.conditions`, `MODE.sub.log`, `MODE.pub.log`, `MODE.flood1.log`, `MODE.csv` (one row per received update), `MODE.final`, `MODE.run.txt` (guest output, including the pids).
