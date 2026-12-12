#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Separates the thread term from the memory figure of a soak CSV.

Usage: memory-analysis.py [--json] CSV [CSV ...]

Fits rss_kb = base + k * threads by least squares over all samples, then reports on the residual
(rss_kb - k * threads, which is what the memory would be at zero threads, plus noise):
  - k, the KiB per thread
  - the residual spread (max - min) in KiB and as a share of the median residual
  - the residual drift: median of the last quarter against the median of the first quarter
  - the linear slope of the residual over time, in KiB per hour
When the thread count never varies, k cannot be fitted; the figure is then reported as not
fitted and the drift and slope are those of rss_kb itself. Only the standard library is used.
"""
import csv
import json
import sys


def median(v):
    s = sorted(v)
    n = len(s)
    return s[n // 2] if n % 2 else (s[n // 2 - 1] + s[n // 2]) / 2


def lsq(x, y):
    """Slope and intercept of y on x; slope is None when x has no variance."""
    n = len(x)
    mx, my = sum(x) / n, sum(y) / n
    sxx = sum((a - mx) ** 2 for a in x)
    if sxx == 0:
        return None, my
    sxy = sum((a - mx) * (b - my) for a, b in zip(x, y))
    k = sxy / sxx
    return k, my - k * mx


def analyse(path):
    with open(path) as f:
        rows = [{c: float(v) for c, v in r.items()} for r in csv.DictReader(f)]
    rows = [r for r in rows if r["rss_kb"] >= 0 and r["threads"] >= 0]
    if len(rows) < 8:
        return {"file": path, "error": "fewer than 8 usable samples"}
    t = [r["elapsed_s"] for r in rows]
    th = [r["threads"] for r in rows]
    rss = [r["rss_kb"] for r in rows]
    k, base = lsq(th, rss)
    fitted = k is not None
    res = [m - (k * n if fitted else 0) for m, n in zip(rss, th)]
    rn = len(res)
    q = rn // 4
    first, last = median(res[:q]), median(res[-q:])
    slope, _ = lsq(t, res)
    ss_res = sum((r - median(res)) ** 2 for r in res)
    ss_tot = sum((m - sum(rss) / rn) ** 2 for m in rss)
    ss_fit = sum((m - (base + k * n)) ** 2 for m, n in zip(rss, th)) if fitted else ss_tot
    out = {
        "file": path, "samples": rn, "hours": (t[-1] - t[0]) / 3600,
        "threads_min": min(th), "threads_max": max(th), "threads_distinct": len(set(th)),
        "k_kib_per_thread": k, "base_kib": base,
        "rss_min": min(rss), "rss_max": max(rss),
        "rss_spread_pct": 100 * (max(rss) - min(rss)) / median(rss),
        "resid_median": median(res), "resid_spread_kib": max(res) - min(res),
        "resid_spread_pct": 100 * (max(res) - min(res)) / median(res),
        "resid_first_q": first, "resid_last_q": last,
        "resid_drift_kib": last - first, "resid_drift_pct": 100 * abs(last - first) / first,
        "resid_slope_kib_per_hour": slope * 3600 if slope is not None else None,
        "r2_thread_fit": (1 - ss_fit / ss_tot) if fitted and ss_tot else None,
    }
    return out


def show(o):
    if "error" in o:
        return "%s: %s" % (o["file"], o["error"])
    L = ["%s" % o["file"],
         "  samples %d over %.2f h, threads %d to %d (%d distinct values)" % (o["samples"], o["hours"], o["threads_min"], o["threads_max"], o["threads_distinct"]),
         "  raw memory: min %d, max %d KiB, spread %.2f %% of the median" % (o["rss_min"], o["rss_max"], o["rss_spread_pct"])]
    if o["k_kib_per_thread"] is None:
        L.append("  fit rss = base + k*threads: not possible, the thread count never changes; residual = raw memory")
    else:
        L.append("  fit rss = base + k*threads: k = %.2f KiB per thread, base = %.1f KiB, R^2 = %s" % (
            o["k_kib_per_thread"], o["base_kib"], "%.4f" % o["r2_thread_fit"] if o["r2_thread_fit"] is not None else "n/a"))
    L.append("  residual (memory minus thread term): median %.1f KiB, spread %.1f KiB (%.2f %% of median)" % (o["resid_median"], o["resid_spread_kib"], o["resid_spread_pct"]))
    L.append("  residual drift, last quarter vs first quarter: %+.1f KiB (%.2f %%)" % (o["resid_drift_kib"], o["resid_drift_pct"]))
    L.append("  residual linear slope: %s" % ("%+.2f KiB/hour" % o["resid_slope_kib_per_hour"] if o["resid_slope_kib_per_hour"] is not None else "n/a"))
    return "\n".join(L)


def main(argv):
    js = "--json" in argv
    files = [a for a in argv if a != "--json"]
    if not files:
        sys.stderr.write(__doc__)
        return 2
    res = []
    for p in files:
        try:
            res.append(analyse(p))
        except OSError as e:
            res.append({"file": p, "error": str(e)})
    print(json.dumps(res, indent=1) if js else "\n\n".join(show(o) for o in res))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
