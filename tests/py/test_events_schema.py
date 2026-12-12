#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""T-INS-001 and T-INS-002 schema checks, plus self-tests of the checker.

Usage: test_events_schema.py [test_events binary]
The binary can also be given as STELE_EVENTS_BIN. The C test writes its
event corpus (one JSON object per line) into a directory; this script
validates it against stele_schema.py, which was written from
INSPECTOR-UI.md and not from the serialiser."""
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import stele_schema as S  # noqa: E402
from tap import Tap  # noqa: E402

ALL_KINDS = set(S.KINDS)


def read_lines(path):
    with open(path, encoding="utf-8") as f:
        return [ln.rstrip("\n") for ln in f if ln.strip()]


def main():
    tap = Tap("events-schema")
    binary = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("STELE_EVENTS_BIN")
    if not binary:
        tap.skip("T-INS-001 (py) the C event test that writes the corpus passes",
                 "no test_events binary (argv[1] or STELE_EVENTS_BIN)")
        return tap.finish()
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, STELE_CORPUS_DIR=d)
        r = subprocess.run([binary], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        tap.ok(r.returncode == 0, "T-INS-001 (py) the C event test that writes the corpus passes")
        values = read_lines(os.path.join(d, "events-values.jsonl"))
        novalues = read_lines(os.path.join(d, "events-novalues.jsonl"))

    problems, kinds = S.check_stream(values)
    tap.ok(not problems, "T-INS-001 (py) %d events are valid, seq is consecutive" % len(values), problems[:10])
    tap.ok(kinds == ALL_KINDS, "T-INS-001 (py) every event kind of section 3.3 occurs",
           ["missing: %s" % sorted(ALL_KINDS - kinds), "extra: %s" % sorted(kinds - ALL_KINDS)])
    tap.ok(max(len(x.encode()) for x in values) <= S.DGRAM_MAX,
           "T-INS-001 (py) no datagram is larger than %d bytes" % S.DGRAM_MAX)

    problems, kinds = S.check_stream(novalues)
    tap.ok(not problems, "T-INS-002 (py) %d events with ,novalues are valid" % len(novalues), problems[:10])
    leaks = []
    for i, text in enumerate(novalues, 1):
        ev = S.parse(text)
        if ev["k"] in ("w", "obj"):
            if ev["a"] and "vl" not in ev:
                leaks.append("event %d has attributes but no vl" % i)
            for e in ev["a"]:
                if e[2] != "":
                    leaks.append("event %d keeps a value" % i)
        if ev["k"] == "open" and ev["f"] not in (None, "redacted"):
            leaks.append("event %d keeps a filter" % i)
    tap.ok(not leaks, "T-INS-002 (py) no value text survives, lengths are reported", leaks[:10])
    tap.ok(not any("TOPSECRETVALUE" in x for x in novalues),
           "T-INS-002 (py) the secret value written by the test appears nowhere in the stream")
    wl = [S.parse(x) for x in novalues if S.parse(x)["k"] == "w" and S.parse(x)["cseq"] == 4]
    tap.ok(len(wl) == 1 and wl[0]["vl"] == [4, 14],
           "T-INS-002 (py) vl holds the byte length of each value (22.0 is 4, TOPSECRETVALUE is 14)")

    # The checker has to reject broken input, or the checks above prove nothing.
    base = values[0]
    bad = {
        "unknown kind": base.replace('"k":"hello"', '"k":"nope"'),
        "v is 2": base.replace('"v":1', '"v":2'),
        "not JSON": base[:-1],
        "duplicate key": base[:-1] + ',"seq":9}',
        "too large": base[:-1] + ',"pad":"' + "x" * 1300 + '"}',
        "t with microseconds": base.replace('"t":', '"t":0.0001', 1) if False else
        '{"v":1,"src":"a","seq":1,"t":1.0005,"k":"close","ocb":1}',
        "missing field": '{"v":1,"src":"a","seq":1,"t":1.000,"k":"close"}',
        "bad enum": '{"v":1,"src":"a","seq":1,"t":1.000,"k":"cr","p":"/a","type":"x","ocb":0,"pid":1}',
        "vt with vl": '{"v":1,"src":"a","seq":1,"t":1.000,"k":"w","p":"/a","cseq":1,"a":[["x","","1",""]],'
                      '"d":[],"vt":[5],"vl":[1],"ocb":0,"pid":1,"prio":10,"np":false}',
        "relative path": '{"v":1,"src":"a","seq":1,"t":1.000,"k":"tr","p":"a","ocb":0,"pid":1}',
    }
    rejected = [n for n, t in bad.items() if S.check_event(t)]
    tap.ok(len(rejected) == len(bad), "T-INS-001 (py) the checker rejects %d kinds of broken events" % len(bad),
           ["accepted: " + n for n in bad if n not in rejected])
    gap = [values[0], values[1].replace('"seq":2', '"seq":5')]
    tap.ok(any("seq" in p for p in S.check_stream(gap)[0]), "T-INS-001 (py) the checker notices a sequence gap")
    return tap.finish()


if __name__ == "__main__":
    sys.exit(main())
