#!/usr/bin/env python3
"""Checks for the committed sample data (tests/data)."""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import stele_schema as S  # noqa: E402
from tap import Tap  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SAMPLE = os.path.join(ROOT, "tests", "data", "hvac-session.stelerec")


def main():
    tap = Tap("sample-data")
    with open(SAMPLE, encoding="utf-8") as f:
        lines = [ln.rstrip("\n") for ln in f if ln.strip()]
    problems = S.check_recording(lines)
    tap.ok(not problems, "T-DAT-001 hvac-session.stelerec matches the .stelerec schema",
           problems[:10])
    header = S.parse(lines[0])
    tap.ok(header["label"] == "sim1" and header["source"] == "stele-sim",
           "T-DAT-001 the header names the simulator as its source")
    hello = S.parse(lines[1])
    tap.ok(hello["k"] == "hello" and hello.get("mode") == "sim",
           "T-DAT-001 the hello event is honest: mode is sim")
    kinds = [S.parse(l)["k"] for l in lines[1:]]
    tap.ok("cr" in kinds and "w" in kinds and "open" in kinds and "close" in kinds,
           "T-DAT-001 the session holds creates, writes and the display subscriber")
    replay = os.environ.get("STELE_REPLAY_BIN")
    if replay:
        r = subprocess.run([replay, "-n", SAMPLE], capture_output=True, text=True)
        tap.ok(r.returncode == 0 and "skipped 0" in r.stdout,
               "T-INS-010 (py) stele-replay -n accepts the sample", [r.stdout, r.stderr])
    else:
        tap.skip("T-INS-010 (py) stele-replay -n accepts the sample", "STELE_REPLAY_BIN not set")
    return tap.finish()


if __name__ == "__main__":
    sys.exit(main())
