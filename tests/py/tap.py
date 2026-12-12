# SPDX-License-Identifier: Apache-2.0
"""Tiny TAP writer for the Python checks (standard library only)."""
import sys


class Tap:
    def __init__(self, suite):
        self.n = 0
        self.failed = 0
        self.skipped = 0
        print("TAP version 13")
        print("# suite: " + suite)

    def ok(self, cond, name, diag=None):
        self.n += 1
        if cond:
            print("ok %d - %s" % (self.n, name))
        else:
            self.failed += 1
            print("not ok %d - %s" % (self.n, name))
            for d in diag or []:
                print("# " + d)

    def skip(self, name, reason):
        self.n += 1
        self.skipped += 1
        print("ok %d - %s # SKIP %s" % (self.n, name, reason))

    def finish(self):
        print("1..%d" % self.n)
        print("# tests %d pass %d fail %d skip %d" %
              (self.n, self.n - self.failed - self.skipped, self.failed, self.skipped))
        sys.stdout.flush()
        return 1 if self.failed else 0
