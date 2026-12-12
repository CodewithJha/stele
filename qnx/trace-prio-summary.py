#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Summarise a traceprinter listing of a priority-demo run (see qnx/trace-prio.sh).

usage: trace-prio-summary.py FULL.txt GAUGE_PID[,GAUGE_PID...] [FLOOD_PID]

For each listed process: how many times one of its threads became READY (THREADY) and how long it
took to reach THRUNNING on a CPU (microseconds, from the trace time stamps). Then the first few
cases where a gauge thread became READY while a flood thread was on a CPU, with the next events.
t: in the listing is seconds.milliseconds.microseconds since the start of the trace.
"""
import re
import sys

full = sys.argv[1]
gauge = set(sys.argv[2].split(","))
flood = sys.argv[3] if len(sys.argv) > 3 else None
rx = re.compile(r"^e:(\d+) t:(\d+)\.(\d+)\.(\d+)us CPU:(\d+) THREAD\s+:(THREADY|THRUNNING)\s+pid:(\d+) tid:(\d+)")
ev = []
for line in open(full, errors="replace"):
    m = rx.match(line)
    if m:
        t = int(m[2]) * 10**6 + int(m[3]) * 1000 + int(m[4])
        ev.append((t, int(m[5]), m[6], m[7], m[8], line.rstrip()))


def latencies(pid):
    ready = {}
    out = []
    for t, cpu, st, p, tid, _ in ev:
        if p != pid:
            continue
        if st == "THREADY":
            ready.setdefault(tid, t)
        elif tid in ready:
            out.append(t - ready.pop(tid))
    return out


def report(name, pid):
    lat = sorted(latencies(pid))
    if not lat:
        print("%-8s pid %-7s no THREADY/THRUNNING pairs" % (name, pid))
        return
    print("%-8s pid %-7s ready->running pairs %5d  median %5d us  p99 %6d us  max %7d us" % (
        name, pid, len(lat), lat[len(lat) // 2], lat[min(len(lat) - 1, len(lat) * 99 // 100)], lat[-1]))


for p in sorted(gauge):
    report("gauge", p)
if flood:
    report("flood", flood)

if flood:
    on_cpu = {}
    shown = 0
    print()
    print("Gauge thread READY while a flood thread is on a CPU (first 4):")
    for i, (t, cpu, st, p, tid, line) in enumerate(ev):
        if st == "THRUNNING":
            on_cpu[cpu] = p
        if st == "THREADY" and p in gauge and flood in on_cpu.values() and shown < 4:
            print("--")
            for e in ev[i:i + 6]:
                print(e[5])
            shown += 1
