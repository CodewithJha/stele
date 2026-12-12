#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Collect the T-PRIO-001 run logs into docs/evidence/priority/results.csv.

Standard library only. Reads <mode>-<round>.{pub,sub,flood}.log written by
tests/conformance/run-prio.sh and copies the numbers the programs printed; it computes
nothing except the median gap, which comes from the per-update CSV of the same run.

    python3 tools/prio-summary.py [DIR]
"""
import csv
import glob
import os
import re
import statistics
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIR = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "docs", "evidence", "priority")
FIELDS = ["mode", "round", "pub_written", "pub_slow_writes", "pub_late_wakeups", "pub_max_write_us", "sub_updates",
          "sub_missed", "sub_late", "sub_max_gap_us", "sub_median_gap_us", "sub_last", "final_seq", "flood_writes",
          "flood_failed", "flood_max_write_us"]


def kv(path):
    try:
        text = open(path).read()
    except OSError:
        return {}
    return {k: int(v) for k, v in re.findall(r"(\w+) (-?\d+)", text)}


def main():
    rows = []
    for pub in sorted(glob.glob(os.path.join(DIR, "*-*.pub.log"))):
        tag = os.path.basename(pub)[: -len(".pub.log")]
        mode, rnd = tag.rsplit("-", 1)
        base = os.path.join(DIR, tag)
        p, s = kv(pub), kv(base + ".sub.log")
        floods = [kv(x) for x in sorted(glob.glob(base + ".flood*.log"))]
        f = {"writes": sum(x.get("writes", 0) for x in floods), "failed": sum(x.get("failed", 0) for x in floods),
             "max_write_us": max([x.get("max_write_us", 0) for x in floods])} if floods else {}
        gaps = []
        try:
            with open(base + ".csv", newline="") as fh:
                gaps = [int(r["gap_us"]) for r in csv.DictReader(fh) if int(r["gap_us"]) > 0]
        except OSError:
            pass
        final = re.search(r"seq:n:(\d+)", open(base + ".final").read()) if os.path.exists(base + ".final") else None
        rows.append({
            "mode": mode, "round": rnd, "pub_written": p.get("written"), "pub_slow_writes": p.get("slow_writes"),
            "pub_late_wakeups": p.get("late_wakeups"), "pub_max_write_us": p.get("max_write_us"),
            "sub_updates": s.get("updates"), "sub_missed": s.get("missed"), "sub_late": s.get("late"),
            "sub_max_gap_us": s.get("max_gap_us"), "sub_median_gap_us": int(statistics.median(gaps)) if gaps else "",
            "sub_last": s.get("last"), "final_seq": final.group(1) if final else "", "flood_writes": f.get("writes", ""),
            "flood_failed": f.get("failed", ""), "flood_max_write_us": f.get("max_write_us", ""),
        })
    out = os.path.join(DIR, "results.csv")
    with open(out, "w", newline="") as fh:
        w = csv.DictWriter(fh, FIELDS)
        w.writeheader()
        w.writerows(rows)
    print("wrote", os.path.relpath(out, ROOT), len(rows), "rows")


if __name__ == "__main__":
    main()
