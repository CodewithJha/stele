#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Checks of the soak harness itself (tests/soak): a short run against the
in-process core, and negative checks that the verification pass notices a
write log that does not match the stored state. They do not replace T-SOAK-001."""
import csv
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tap import Tap  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BIN = os.environ.get("STELE_SOAK_BIN", os.path.join(ROOT, "build", "host", "bin", "soak"))


def kv(text):
    return dict(l.split("=", 1) for l in text.splitlines() if "=" in l)


def main():
    tap = Tap("soak")
    if not os.path.exists(BIN):
        tap.skip("T-SOAK-010 soak harness short run", "soak binary not built")
        return tap.finish()
    d = tempfile.mkdtemp(prefix="stele-soak-test-")
    try:
        pd = os.path.join(d, "p")
        os.mkdir(pd)
        args = [BIN, "--backend", "core", "--persist", pd, "--duration", "9", "--sample", "2",
                "--compact-every", "3", "--rate", "200", "--churn-per-min", "600", "--csv", d + "/s.csv", "--wlog", d + "/w.log",
                "--summary", d + "/s.txt", "--anomalies", d + "/a.log", "--sync", "always"]
        r = subprocess.run(args, capture_output=True, text=True, timeout=120)
        s = kv(r.stdout)
        tap.ok(r.returncode == 0 and s.get("verify_live") == "PASS" and s.get("verify_restart") == "PASS",
               "T-SOAK-010 short core run: exit 0, live and after-restart verification pass",
               [r.stdout[-600:], r.stderr[-300:]])
        tap.ok(int(s.get("acked_writes", 0)) > 500 and s.get("write_errors") == "0" and s.get("read_errors") == "0",
               "T-SOAK-011 the mixed workload ran: writes acknowledged, 0 write errors, 0 read errors",
               [str(s)])
        rows = list(csv.DictReader(open(d + "/s.csv")))
        want = "elapsed_s rss_kb fds threads journal_bytes snapshot_bytes acked_writes write_errors read_errors events_lost".split()
        tap.ok(len(rows) >= 4 and all(c in rows[0] for c in want) and int(rows[-1]["rss_kb"]) > 0,
               "T-SOAK-012 the sampler wrote a CSV with the required columns and real values", [str(rows[:1])])
        tap.ok(int(rows[-1]["compactions"]) >= 1, "T-SOAK-013 a journal compaction ran during the run",
               [rows[-1]["compactions"]])
        tap.ok(int(rows[-1]["persist_dir_bytes"]) < (16 << 20) and int(rows[-1]["wlog_bytes"]) < (16 << 20),
               "T-SOAK-014 disk use stays bounded (persistence directory and write log under 16 MiB)")
        # negative checks: the verifier must object to a log that does not match the stored state
        log = open(d + "/w.log").read().splitlines(True)
        idx = [i for i, l in enumerate(log) if l.startswith("W\t/soak/pub0/o0\tp\ta0\t")]
        bad = list(log)
        if idx:
            bad[idx[-1]] = re.sub(r"\t[^\t\n]*\n$", "\tp0.999999.0\n", bad[idx[-1]])
        open(d + "/bad1.log", "w").write("".join(bad))
        v = subprocess.run([BIN, "--backend", "core", "--persist", pd, "--verify-only", "yes", "--wlog", d + "/bad1.log"],
                           capture_output=True, text=True, timeout=60)
        tap.ok(bool(idx) and v.returncode == 1 and "verify=FAIL" in v.stdout,
               "T-SOAK-015 verification fails when one acknowledged value in the log differs from the stored one", [v.stdout])
        dels = [l for l in log if l.startswith("D\t")]
        bad2 = [l for l in log if l != (dels[0] if dels else "")]
        open(d + "/bad2.log", "w").write("".join(bad2))
        v = subprocess.run([BIN, "--backend", "core", "--persist", pd, "--verify-only", "yes", "--wlog", d + "/bad2.log"],
                           capture_output=True, text=True, timeout=60)
        tap.ok(bool(dels) and v.returncode == 1 and "verify=FAIL" in v.stdout,
               "T-SOAK-016 verification fails when a deleted churn object is still in the model", [v.stdout])
        v = subprocess.run([BIN, "--backend", "core", "--persist", pd, "--verify-only", "yes", "--wlog", d + "/w.log"],
                           capture_output=True, text=True, timeout=60)
        tap.ok(v.returncode == 0 and "verify=PASS" in v.stdout,
               "T-SOAK-017 verification of the intact log against the recovered files passes", [v.stdout])
    finally:
        shutil.rmtree(d, ignore_errors=True)
    return tap.finish()


if __name__ == "__main__":
    sys.exit(main())
