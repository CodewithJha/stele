#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Cut the relevant events out of a full traceprinter listing (see qnx/trace-wait.sh).

usage: trace-wait-excerpt.py FULL.txt STELED_PID READER_PID WRITER_PID

Part 1: the reader's MsgSend to steled, the reader entering REPLY-blocked state (THREPLY) and
        steled's thread going back to MsgReceive without replying (_RESMGR_NOREPLY).
Part 2: the writer's MsgSend to steled, steled's MsgReply to the blocked reader (REPLY_MESSAGE
        to the reader's pid) and the reader becoming READY again.
The time stamp t: is seconds.milliseconds.microseconds since the start of the trace.
"""
import re
import sys

full, spid, rpid, wpid = sys.argv[1:5]
lines = []
cur = None
for raw in open(full, errors="replace").read().split("\n"):
    if raw.startswith("e:"):
        cur = [raw]
        lines.append(cur)
    elif cur is not None and raw.startswith(" "):
        cur.append(raw)


def ts(ev):
    m = re.search(r"t:(\d+)\.(\d+)\.(\d+)us", ev[0])
    return int(m[1]) * 10**6 + int(m[2]) * 1000 + int(m[3]) if m else 0


def reader_replyblocked(ev):
    return "THREPLY" in ev[0] and "pid:%s tid:1 " % rpid in ev[0]


# the reader's longest REPLY-blocked stretch is the ?wait read
blocks = [i for i, ev in enumerate(lines) if reader_replyblocked(ev)]
g = max(range(len(blocks) - 1), key=lambda k: ts(lines[blocks[k + 1]]) - ts(lines[blocks[k]]))
gi = blocks[g]
# the reply that ends the stretch
ri = next(i for i in range(gi + 1, len(lines)) if "REPLY_MESSAGE" in lines[i][0] and "pid:%s" % rpid in lines[i][0])
# the writer's message to steled (open, write and close arrive combined in one MsgSend)
wsend = [i for i in range(gi, ri) if "SND_MESSAGE" in lines[i][0] and "pid:%s" % spid in lines[i][0]
         and any("THREPLY" in lines[j][0] and "pid:%s tid:1 " % wpid in lines[j][0] for j in range(i, min(i + 4, len(lines))))]
wi = wsend[0] if wsend else ri - 40
# the writer is released only after the reader: steled replies to the reader first
wr = next(i for i in range(ri, len(lines)) if "REPLY_MESSAGE" in lines[i][0] and "pid:%s" % wpid in lines[i][0])
pids = (spid, rpid, wpid)


def involved(head):
    return any(("pid:%s " % p in head) or head.rstrip().endswith("pid:%s" % p) for p in pids)


def keep(k):
    head = lines[k][0]
    if re.search(r"COMM\s*:(SND_MESSAGE|REC_MESSAGE|REPLY_MESSAGE)", head):
        return involved(head)
    if re.search(r"THREAD\s*:(THREPLY|THRECEIVE|THREADY|THRUNNING)", head):
        return involved(head)
    # the kernel call that goes with a kept message event (shows rcvid, coid, message type)
    if re.search(r"KER_(CALL|EXIT)\s*:MSG_(SENDV|RECEIVEV|REPLYV)", head):
        return any(re.search(r"COMM\s*:", lines[j][0]) and involved(lines[j][0])
                   for j in range(max(0, k - 1), min(len(lines), k + 4)))
    return False


def emit(title, a, b):
    print("=== %s ===" % title)
    for k in range(a, b):
        if keep(k):
            print("\n".join(lines[k]))
    print()


print("steled pid %s, reader pid %s, writer pid %s" % pids)
for i in (i for i, ev in enumerate(lines) if "PROCCREATE" in ev[0] and "pid:%s" % rpid in ev[0]):
    print(lines[i][0])
print()
emit("1. reader blocks (MsgSend -> REPLY-blocked), steled returns to MsgReceive", gi - 25, gi + 40)
emit("2. writer sends, steled replies to the blocked reader (MsgReply), reader READY", wi - 2, wr + 3)
print("REPLY-blocked from t:%d us to t:%d us = %.3f s" % (ts(lines[gi]), ts(lines[ri]), (ts(lines[ri]) - ts(lines[gi])) / 1e6))
