#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Writes SOAK-RESULT.md from the CSVs and summaries a soak run left in a directory.
Usage: mkresult.py OUTDIR SECONDS SAMPLE   (Markdown goes to stdout)
Every number is read from the files; nothing is estimated."""
import csv
import importlib.util
import os
import sys

out, secs, sample = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
JOURNAL_LIMIT = 5 << 20  # 4 MiB trigger plus a 1 MiB margin (docs/DECISIONS.md D-107)


_spec = importlib.util.spec_from_file_location("memory_analysis", os.path.join(os.path.dirname(os.path.abspath(__file__)), "memory-analysis.py"))
memory_analysis = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(memory_analysis)


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return None


def kv(path):
    t = read(path)
    return dict(l.split("=", 1) for l in t.splitlines() if "=" in l) if t else None


def rows(path):
    t = read(path)
    if not t:
        return []
    return [{k: float(v) for k, v in r.items()} for r in csv.DictReader(t.splitlines())]


def stats(r, col):
    v = [x[col] for x in r if x[col] >= 0]
    return (v[0], v[-1], max(v), min(v)) if v else None


def flat(r, col):
    """Spread of col after the first hour, relative to its value at one hour."""
    late = [x[col] for x in r if x["elapsed_s"] >= 3600 and x[col] >= 0]
    if not late or r[-1]["elapsed_s"] < 7200:
        return None
    return (max(late) - min(late)) / late[0]


def settled(r, col="rss_kb"):
    """Memory judged at the usual thread count, after a warm-up.

    The memory figure of the guest counts the stacks of the worker threads steled starts for
    bursts of client activity, and those threads exit again. Judging every sample therefore mixes a
    thread burst into the memory figure. Rule: after a warm-up of min(1 h, a third of the run),
    take the samples that have the most common thread count. The spread is (max - min) / median of
    those samples. The drift is the change of the median between their first and last quarter.
    Returns None when the run is too short or too few samples remain."""
    secs_total = r[-1]["elapsed_s"]
    warm = min(3600, secs_total / 3)
    late = [x for x in r if x["elapsed_s"] >= warm and x[col] >= 0 and x["threads"] >= 0]
    if secs_total < 3000 or len(late) < 40:
        return None
    counts = {}
    for x in late:
        counts[x["threads"]] = counts.get(x["threads"], 0) + 1
    usual = max(counts, key=lambda k: (counts[k], -k))
    m = [x[col] for x in late if x["threads"] == usual]
    if len(m) < 40:
        return None
    srt = sorted(m)
    med = srt[len(srt) // 2]
    q = len(m) // 4
    first = sorted(m[:q])[q // 2]
    last = sorted(m[-q:])[q // 2]
    peak = max(late, key=lambda x: x[col])
    per_thread = (peak[col] - med) / (peak["threads"] - usual) if peak["threads"] > usual else None
    return {"warm": warm, "usual": usual, "n": len(m), "of": len(late), "min": min(m), "max": max(m), "med": med,
            "spread": (max(m) - min(m)) / med, "drift": abs(last - first) / first, "peak": peak[col],
            "peak_threads": peak["threads"], "per_thread": per_thread}


def section(name, prefix, has_steled_pid):
    s = kv(os.path.join(out, prefix + "-soak-summary.txt"))
    r = rows(os.path.join(out, prefix + "-soak.csv"))
    L = ["", "## " + name, ""]
    if not r:
        err = (read(os.path.join(out, prefix + "-error")) or "no data files").strip()
        return L + ["No CSV was produced (" + err + "). Nothing to report for this variant."], False, ["no CSV"]
    anomalies = []
    complete = s is not None
    if not complete:
        anomalies.append("the run did not write its final summary (still running, killed or crashed); figures below are from the CSV so far")
    last = r[-1]
    L.append("| Quantity | Value |")
    L.append("|---|---|")
    L.append("| Duration (last sample) | %d s of %d s planned, sampled every %d s (%d rows) |" % (last["elapsed_s"], secs, sample, len(r)))
    if s:
        L.append("| Stop reason | %s |" % s["stop_reason"])
    L.append("| Writes acknowledged | %d |" % last["acked_writes"])
    L.append("| Write errors | %d |" % last["write_errors"])
    L.append("| Read and subscriber errors | %d |" % last["read_errors"])
    L.append("| Events lost (gaps in the gauge sequence seen by its subscriber) | %d |" % last["events_lost"])
    L.append("| Subscriber reads / object reads | %d / %d |" % (last["sub_reads"], last["object_reads"]))
    if s:
        L.append("| Churn objects created / deleted | %s / %s |" % (s["churn_created"], s["churn_deleted"]))
    for col, label, unit in (("rss_kb", "Memory of the process under test (%s)" % ("MAP_PRIVATE KiB, procfs" if has_steled_pid else "resident KiB, whole soak process"), "KiB"),
                             ("fds", "Open descriptors / connections", ""), ("threads", "Threads", "")):
        st = stats(r, col)
        if st:
            L.append("| %s: start / end / max | %d / %d / %d %s |" % (label, st[0], st[1], st[2], unit))
        else:
            L.append("| %s | not available |" % label)
    L.append("| Journal bytes: max | %d |" % max(x["journal_bytes"] for x in r))
    L.append("| Snapshot bytes: max | %d |" % max(x["snapshot_bytes"] for x in r))
    L.append("| Persistence directory bytes: max | %d |" % max(x["persist_dir_bytes"] for x in r))
    L.append("| Journal compactions seen | %d |" % last["compactions"])
    L.append("| Write log bytes | %d |" % last["wlog_bytes"])
    f = flat(r, "rss_kb")
    L.append("| Memory spread after the first hour | %s |" % ("%.2f %% (limit 5 %%)" % (100 * f) if f is not None else "not evaluated: the run is shorter than 2 hours"))
    st2 = settled(r)
    if st2:
        L.append("| Settled memory (rule below): warm-up %d s, %d of %d samples at %d threads, min / median / max | %d / %d / %d KiB |" % (st2["warm"], st2["n"], st2["of"], st2["usual"], st2["min"], st2["med"], st2["max"]))
        L.append("| Settled memory spread (limit 5 %%) | %.2f %% |" % (100 * st2["spread"]))
        L.append("| Settled memory drift, first to last quarter (limit 5 %%) | %.2f %% |" % (100 * st2["drift"]))
        if st2["per_thread"] is not None:
            L.append("| Peak in the run | %d KiB at %d threads (%.0f KiB per extra thread over the median) |" % (st2["peak"], st2["peak_threads"], st2["per_thread"]))
    ma = memory_analysis.analyse(os.path.join(out, prefix + "-soak.csv"))
    if "error" not in ma:
        if ma["k_kib_per_thread"] is None:
            L.append("| Thread term of the memory (tests/soak/memory-analysis.py) | not fitted: the thread count stayed at %d |" % ma["threads_min"])
        else:
            L.append("| Thread term of the memory (tests/soak/memory-analysis.py) | %.1f KiB per thread (fit rss = base + k * threads, R^2 %.4f, threads %d to %d) |" % (ma["k_kib_per_thread"], ma["r2_thread_fit"], ma["threads_min"], ma["threads_max"]))
        L.append("| Thread-corrected residual: median / spread | %.0f KiB / %.0f KiB (%.2f %%) |" % (ma["resid_median"], ma["resid_spread_kib"], ma["resid_spread_pct"]))
        L.append("| Thread-corrected residual drift, first to last quarter (limit 5 %%) | %+.0f KiB (%.2f %%) |" % (ma["resid_drift_kib"], ma["resid_drift_pct"]))
        if ma["resid_slope_kib_per_hour"] is not None:
            L.append("| Thread-corrected residual slope | %+.2f KiB per hour |" % ma["resid_slope_kib_per_hour"])
        if ma["resid_drift_pct"] > 5:
            anomalies.append("thread-corrected memory drift %.2f %% above 5 %%" % ma["resid_drift_pct"])
    if s:
        L.append("| Final verification, live state | %s (%s objects, %s attributes) |" % (s["verify_live"], s["verify_live_objects"], s["verify_live_attrs"]))
        if "verify_restart" in s:
            L.append("| Final verification after an orderly stop and recovery | %s (%s objects, %s attributes) |" % (s["verify_restart"], s["verify_restart_objects"], s["verify_restart_attrs"]))
        if s["verify_live"] != "PASS":
            anomalies.append("live verification failed: " + s.get("verify_live_first_error", ""))
        if s.get("verify_restart", "PASS") != "PASS":
            anomalies.append("verification after restart failed: " + s.get("verify_restart_first_error", ""))
    if last["write_errors"] or last["read_errors"]:
        anomalies.append("%d write errors and %d read errors (see the anomaly file)" % (last["write_errors"], last["read_errors"]))
    if st2 and (st2["spread"] > 0.05 or st2["drift"] > 0.05):
        anomalies.append("settled memory spread %.2f %% or drift %.2f %% above 5 %%" % (100 * st2["spread"], 100 * st2["drift"]))
    elif st2 is None and f is not None and f > 0.05:
        anomalies.append("memory spread after the first hour is %.2f %%, above 5 %%" % (100 * f))
    if max(x["journal_bytes"] for x in r) > JOURNAL_LIMIT:
        anomalies.append("journal exceeded %d bytes" % JOURNAL_LIMIT)
    an = read(os.path.join(out, prefix + "-soak-anomalies.log"))
    lines = [l for l in (an or "").splitlines() if l.strip()]
    if lines:
        anomalies.append("%d lines in the anomaly file, first: %s" % (len(lines), lines[0]))
    if has_steled_pid:
        e = (read(os.path.join(out, prefix + "-steled.pid.end")) or "").strip()
        if e:
            L.append("| steled process | %s |" % e)
            parts = e.replace(",", "").split()
            if len(parts) >= 8 and parts[4] != parts[-1]:
                anomalies.append("steled pid changed: " + e)
        else:
            anomalies.append("no end-of-run steled pid check was recorded")
    L.append("| Exit status of the soak program | %s |" % ((read(os.path.join(out, prefix + "-soak.exit")) or read(os.path.join(out, prefix + "-soak.exit")) or "not recorded").strip()))
    ok = complete and not anomalies and last["elapsed_s"] >= secs - 2 * sample
    return L, ok, anomalies


print("# T-SOAK-001 result")
print()
print("Generated by tests/soak/mkresult.py from the files in this directory. Every number below is read from them.")
print("Started %s, finished %s (UTC)." % ((read(os.path.join(out, "started.txt")) or "?").strip(), (read(os.path.join(out, "finished.txt")) or "not finished").strip()))
print()
print("What ran: the soak driver (tests/soak/soak.c, see tests/soak/README.md) at %d s per variant. The guest variant drives steled on QNX 8.0 x86_64 under QEMU (software emulation, 2 CPUs) through /pps. The host variant drives the portable core in the driver's own process on Linux (there is no separate steled process on the host)." % secs)
print()
print("Memory rule: the old check (spread of every sample after the first hour, against the value at one hour) is still printed as a figure. The verdict uses the settled rule: after a warm-up of min(1 h, a third of the run), keep the samples at the most common thread count; their spread (max - min) / median and their drift (median of the last quarter against the first quarter) must each stay within 5 %. A thread burst is reported as the peak and not judged, because the guest figure counts thread stacks that are given back when the threads exit. A real leak would show as drift, which this rule does judge. Each section also reports the thread-corrected residual of tests/soak/memory-analysis.py (a least-squares fit of memory = base + k * threads, then the drift and the slope of what is left); its drift is judged against the same 5 %.")
verdicts = []
allan = []
for name, prefix, g in (("QNX guest (steled)", "guest", True), ("Host (core in-process)", "host", False)):
    L, ok, an = section(name, prefix, g)
    print("\n".join(L))
    verdicts.append((name, ok))
    allan += [(name, a) for a in an]
print()
print("## Anomalies")
print()
if allan:
    for n, a in allan:
        print("- %s: %s" % (n, a))
else:
    print("None recorded.")
print()
print("## Verdict against T-SOAK-001 (as far as this run can show)")
print()
for n, ok in verdicts:
    print("- %s: %s" % (n, "no anomaly, run length reached" if ok else "NOT a clean pass (see anomalies and the table)"))
print()
print("Limits of this run: the full T-SOAK-001 plan is 8 hours with the bridge to Mosquitto and the HVAC and media demos; this run is %d s without those (docs/DECISIONS.md D-104 to D-108). The memory figure of the guest is the process manager's MAP_PRIVATE count, not a pidin RSS. No claim is made about QNX itself." % secs)
