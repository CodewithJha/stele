#!/usr/bin/env python3
"""CLI argument checks for stele-replay (issue #2)."""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tap import Tap  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SAMPLE = os.path.join(ROOT, "tests", "data", "hvac-session.stelerec")
MSG = "stele-replay: -l needs a number of 0 or more"


def run(replay, *args, **kwargs):
    # A 10s ceiling: a never-ending replay (the -l -1 bug) must fail fast,
    # not hang the suite.
    kwargs.setdefault("timeout", 10)
    return subprocess.run([replay, *args], capture_output=True, text=True, **kwargs)


def main():
    tap = Tap("replay-cli")
    replay = os.environ.get("STELE_REPLAY_BIN")
    if not replay:
        tap.skip("T-REP-001 stele-replay CLI checks", "STELE_REPLAY_BIN not set")
        return tap.finish()

    r = run(replay, "-l", "-1", "-n", SAMPLE)
    tap.ok(r.returncode == 1 and MSG in r.stderr,
           "T-REP-001 -l -1 exits 1 with a message naming -l",
           [r.stdout, r.stderr])
    r = run(replay, "-l", "abc", "-n", SAMPLE)
    tap.ok(r.returncode == 1 and MSG in r.stderr,
           "T-REP-002 -l abc exits 1 with the same message",
           [r.stdout, r.stderr])
    r = run(replay, "-l", "99999999999999999999", "-n", SAMPLE)
    tap.ok(r.returncode == 1 and MSG in r.stderr,
           "T-REP-003 -l 99999999999999999999 (overflow) exits 1",
           [r.stdout, r.stderr])
    r = run(replay, "-l", "4294967296", "-n", SAMPLE)
    tap.ok(r.returncode == 1 and MSG in r.stderr,
           "T-REP-004 -l 4294967296 (UINT_MAX + 1) exits 1",
           [r.stdout, r.stderr])
    for opt in ["-s", "-m", "-l", "-d", "-r", "-o", "-j"]:
        r = run(replay, opt)
        tap.ok(r.returncode == 1 and "stele-replay: %s needs a value" % opt in r.stderr
               and "unknown option" not in r.stderr,
               "T-REP-005 %s as the last argument reports a missing value" % opt,
               [r.stdout, r.stderr])
    # -l 2 replays the sample twice in real time (~23s): give it room.
        r = run(replay, "-n", "-l", "2", SAMPLE, timeout=60)
            tap.ok(r.returncode == 0 and "applied 136" in r.stdout,
                              "T-REP-006 -l 2 still replays the sample twice",
                              [r.stdout, r.stderr])
    try:
        # -l 0 means forever: it must be accepted (keep looping), not refuse.
        run(replay, "-n", "-l", "0", SAMPLE, timeout=2)
        accepted = False
    except subprocess.TimeoutExpired:
        accepted = True
    tap.ok(accepted, "T-REP-007 -l 0 is still accepted (replays forever)")
    return tap.finish()


if __name__ == "__main__":
    sys.exit(main())
