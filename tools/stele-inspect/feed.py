#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Sends a .stelerec file to a stele-inspect as UDP datagrams, one per event.

For demos and for checking gap rows: --drop N leaves out every Nth event but
keeps the sequence numbers, so the inspector sees real gaps. Not part of the
target software. Standard library only."""
import argparse
import json
import socket
import sys
import time


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("file", help=".stelerec file")
    p.add_argument("--to", default="127.0.0.1:5599", help="inspector UDP address (default %(default)s)")
    p.add_argument("--speed", type=float, default=0.0, help="1 is real time, 0 is as fast as possible (default 0)")
    p.add_argument("--drop", type=int, default=0, metavar="N", help="do not send every Nth event")
    p.add_argument("--src", help="source name to use instead of the recording label")
    p.add_argument("--time-offset", action="store_true",
                   help="shift event times so the newest is now (the inspector shows ages from event time)")
    a = p.parse_args()
    host, _, port = a.to.rpartition(":")
    with open(a.file, encoding="utf-8") as f:
        lines = [json.loads(l) for l in f if l.strip()]
    header, events = lines[0], lines[1:]
    label = a.src or header.get("label", "feed")
    t0 = header["t0"]
    shift = time.time() - (t0 + events[-1]["dt"]) if a.time_offset and events else 0.0
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    seqs = {}
    start = time.monotonic()
    sent = dropped = 0
    for i, ev in enumerate(events, 1):
        if a.speed > 0:
            wait = ev["dt"] / a.speed - (time.monotonic() - start)
            if wait > 0:
                time.sleep(wait)
        src = ev.get("src", label)
        seqs[src] = seqs.get(src, 0) + 1
        out = {"v": 1, "src": src, "seq": seqs[src], "t": round(t0 + ev["dt"] + shift, 3)}
        out.update({k: v for k, v in ev.items() if k not in ("dt", "src")})
        if a.drop and i % a.drop == 0:
            dropped += 1
            continue
        data = json.dumps(out, separators=(",", ":")).encode()
        if len(data) > 1200:
            print("event %d is %d bytes, over the 1200 byte limit; skipped" % (i, len(data)), file=sys.stderr)
            continue
        sock.sendto(data, (host or "127.0.0.1", int(port)))
        sent += 1
    print("feed: sent %d events, left out %d" % (sent, dropped))


if __name__ == "__main__":
    main()
