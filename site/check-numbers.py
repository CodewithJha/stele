#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Fail if a figure on the page is not present in its evidence file.

Run from anywhere: python3 site/check-numbers.py
"""
import pathlib, re, sys

root = pathlib.Path(__file__).resolve().parent.parent
ev = root / "docs" / "evidence"
page = (root / "site" / "index.html").read_text()
text = re.sub(r"<[^>]+>", "", page).replace("&nbsp;", " ")

checks = [
    ("target/conformance-enc-nb.tap", "# tests 87, pass 87, fail 0, skip 0", "87 of 87"),
    ("target/killtorture-2026-12-07.log", "cycles=238 acks=200951 failed_verifies=0", "238 kills"),
    ("target/killtorture-2026-12-07.log", "objects=64", "64 objects"),
    ("target/powercut-always-2026-12-07.log", "cycles=18 acks_received=55653 objects_verified=1152 corrupt_or_lost=0", "1,152 objects"),
    ("fuzz/SUMMARY.md", "| total | 351,705,058 |", "351,705,058"),
    ("soak-3h-v2/SOAK-RESULT.md", "| Writes acknowledged | 3034492 |", "3,034,492"),
    ("soak-3h-v2/SOAK-RESULT.md", "13668 / 13668 / 13668 KiB", "13,668"),
    ("soak-3h-v2/SOAK-RESULT.md", "| Writes acknowledged | 3876400 |", "3,876,400"),
    ("soak-3h-v2/SOAK-RESULT.md", "| Settled memory drift, first to last quarter (limit 5 %) | 0.50 % |", "0.50"),
    ("qpp/qpp-mirror-guest.tap", "# 8 passed, 0 failed", "8 of 8"),
    ("scan/summary.md", "| **Sum of target rows** | | | | **17** | **342 (35)** | **7** | **10** | **0** | **0** |", "342 matches, 35 of them heuristic"),
    ("scan/summary.md", "**9 distinct scanner features**: 4 supported,\n5 partial and 0 not supported", "4 are supported and 5 partial"),
    ("libpps/guest-tests.log", "# tests 15 pass 14 fail 1 skip 0", "37 of 40"),
    ("libpps/guest-tests.log", "# tests 2 pass 0 fail 2 skip 0", "37 of 40"),
    ("libpps/fuzz-pps-summary.txt", "executions 3,581,028, crashes 0", "3,581,028"),
]
bad = 0
for f, needle, shown in checks:
    body = (ev / f).read_text(errors="replace")
    ok_ev = needle in body
    ok_page = shown in text
    if not (ok_ev and ok_page):
        bad += 1
        print("FAIL", f, "| evidence:", ok_ev, "| page:", ok_page, "|", needle)
    else:
        print("ok  ", f, "-", shown)
n_ev = sum(1 for l in (ev / "site-replay/guest-session.stelerec").read_text().splitlines() if l.strip()) - 1
shim = (root / "site" / "try-shim.js").read_text()
if n_ev != 223 or "223 events" not in text or "223 events" not in shim:
    bad += 1
    print("FAIL site-replay/guest-session.stelerec has", n_ev, "events; page and shim say 223")
else:
    print("ok   site-replay/guest-session.stelerec - 223 events")
sys.exit(1 if bad else 0)
