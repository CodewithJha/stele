#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""make help lists the main targets (T-MAKE-001)."""
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tap import Tap  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def main():
    tap = Tap("make-help")
    make = shutil.which("make")
    if not make:
        tap.skip("T-MAKE-001 make help lists the main targets", "make not found")
        return tap.finish()
    r = subprocess.run([make, "-s", "help"], cwd=ROOT, capture_output=True, text=True, timeout=60)
    want = ["host", "test", "asan", "qnx", "clean", "help"]
    missing = [t for t in want if not any(l.split()[:1] == [t] for l in r.stdout.splitlines())]
    tap.ok(r.returncode == 0 and not missing,
           "T-MAKE-001 make help exits 0 and lists the main targets",
           ["missing: %s" % missing, r.stderr[-300:]])
    return tap.finish()


if __name__ == "__main__":
    sys.exit(main())
