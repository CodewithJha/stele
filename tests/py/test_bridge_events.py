#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""T-BRG-033 (Stele-added, D-85/D-91): stele-bridge -e sends its br and map events.

Runs the real stele-bridge program (STELE_BRIDGE_BIN, or argv[1]) against plain files standing in
for /pps and the stdlib test broker tests/support/minibroker.py (not Mosquitto). A UDP listener
in this script receives the datagrams, which are checked with stele_schema.py (written from
INSPECTOR-UI.md, not from the serialiser). Expectations come from the files this script writes."""
import os
import signal
import socket
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "support"))
import stele_schema as S  # noqa: E402
from minibroker import Broker  # noqa: E402
from tap import Tap  # noqa: E402

SECRET = "s3cret-value-that-must-not-appear"


def free_port(kind):
    s = socket.socket(socket.AF_INET, kind)
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def make_tree(root):
    os.makedirs(root + "/hvac")
    open(root + "/hvac/.all?delta", "w").close()
    with open(root + "/hvac/status", "w") as f:
        f.write("@status\ntemp_c:n:22.0\nnote::%s\n" % SECRET)


def conf(root, port, events=None):
    ev = "events = %s\n" % events if events else ""
    return ("[bridge]\nmount = %s\nlabel = cli\n%s[export]\npath = %s/hvac/**\n"
            "[mqtt]\nbroker = 127.0.0.1:%d\nkeepalive = 5\n" % (root, ev, root, port))


def stop(p):
    p.send_signal(signal.SIGTERM)
    try:
        p.wait(5)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait()
    return p.returncode


def main():
    tap = Tap("bridge-events")
    binary = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("STELE_BRIDGE_BIN")
    if not binary:
        tap.skip("T-BRG-033 stele-bridge -e sends br and map events", "STELE_BRIDGE_BIN is not set")
        return tap.finish()
    with tempfile.TemporaryDirectory() as d:
        root = d + "/pps"
        make_tree(root)
        want_topic = "stele/cli/state/hvac/status/temp_c"

        # udp: through -e, against a broker: connected state, retained publish counted, map events
        bport = free_port(socket.SOCK_STREAM)
        broker = Broker(bport, host="127.0.0.1").start()
        cfile = d + "/a.conf"
        open(cfile, "w").write(conf(root, bport))
        us = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        us.bind(("127.0.0.1", 0))
        us.settimeout(0.3)
        uport = us.getsockname()[1]
        p = subprocess.Popen([binary, "-c", cfile, "-D", "-e", "udp:127.0.0.1:%d" % uport],
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        dgrams, evs = [], []
        end = time.monotonic() + 10
        while time.monotonic() < end:
            try:
                data = us.recv(4096)
            except socket.timeout:
                data = None
            if data:
                dgrams.append(data.decode("utf-8"))
                evs.append(S.parse(dgrams[-1]))
            if any(e["k"] == "br" and e["state"] == "connected" and e["published"] >= 1 for e in evs) \
                    and any(e["k"] == "map" for e in evs):
                break
        rc = stop(p)
        try:        # the datagrams sent while stopping
            while True:
                data = us.recv(4096)
                dgrams.append(data.decode("utf-8"))
                evs.append(S.parse(dgrams[-1]))
        except socket.timeout:
            pass
        broker.stop()
        us.close()

        problems, kinds = S.check_stream(dgrams)
        tap.ok(len(dgrams) > 0 and not problems,
               "T-BRG-033 %d datagrams are valid events with consecutive seq" % len(dgrams), problems[:10])
        tap.ok(kinds <= {"br", "map"} and {"br", "map"} <= kinds,
               "T-BRG-033 only br and map occur, both do (got %s)" % sorted(kinds))
        tap.ok(all(len(x.encode()) <= S.DGRAM_MAX for x in dgrams), "T-BRG-033 no datagram exceeds 1200 bytes")
        tap.ok(all(e["src"] == "cli/bridge" for e in evs), "T-BRG-033 src is <label>/bridge")
        state_seq = [e["state"] for e in evs if e["k"] == "br"]
        tap.ok("connecting" in state_seq and "connected" in state_seq and
               state_seq.index("connecting") < state_seq.index("connected"),
               "T-BRG-033 br states go connecting, then connected (got %s)" % state_seq[:6])
        conn = [e for e in evs if e["k"] == "br" and e["state"] == "connected"]
        tap.ok(conn and conn[-1]["link"] == "mqtt" and conn[-1]["broker"] == "127.0.0.1:%d" % bport and
               conn[-1]["client_id"] and conn[-1]["published"] >= 1 and conn[-1]["rejected"] == 0,
               "T-BRG-033 br carries link, broker, client_id and counters")
        maps = [e for e in evs if e["k"] == "map" and e["attr"] == "temp_c"]
        tap.ok(maps and maps[0]["topic"] == want_topic and maps[0]["retain"] is True and
               maps[0]["qos"] == 1 and maps[0]["qpp_type"] is None and
               maps[0]["p"] == root + "/hvac/status",
               "T-BRG-033 map names path, attribute, topic, retain and qos", [str(maps[:1])])
        tap.ok(len([e for e in evs if e["k"] == "map" and e["attr"] == "note"]) == 1,
               "T-BRG-033 a map event is sent once per attribute")
        tap.ok(all(SECRET not in x for x in dgrams), "T-BRG-033 no attribute value appears in any datagram")
        tap.ok(rc == 0, "T-BRG-033 the bridge exits 0 on SIGTERM")

        # dry run with a file sink named in the config ("events =") and with ",novalues"
        for spec, name in (("file:%s/ev.jsonl" % d, "events = file: in the config"),
                           ("file:%s/ev2.jsonl,novalues" % d, "events = file:...,novalues")):
            path = spec.split(":", 1)[1].split(",")[0]
            cf = d + "/b.conf"
            open(cf, "w").write(conf(root, 1883, spec))
            p = subprocess.Popen([binary, "-c", cf, "-n", "-D"], stdout=subprocess.DEVNULL,
                                 stderr=subprocess.DEVNULL)
            end = time.monotonic() + 8
            lines = []
            while time.monotonic() < end:
                time.sleep(0.2)
                if os.path.exists(path):
                    lines = [ln for ln in open(path).read().splitlines() if ln.strip()]
                    if any('"k":"map"' in ln for ln in lines):
                        break
            stop(p)
            problems, kinds = S.check_stream(lines)
            tap.ok(lines and not problems and "map" in kinds and kinds <= {"br", "map"},
                   "T-BRG-033 %s: %d valid lines, kinds %s" % (name, len(lines), sorted(kinds)), problems[:5])

        # standard output as the sink
        cf = d + "/c.conf"
        open(cf, "w").write(conf(root, 1883))
        p = subprocess.Popen([binary, "-c", cf, "-n", "-D", "-e", "-"], stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL)
        time.sleep(1.5)
        stop(p)
        out = [ln for ln in p.stdout.read().decode().splitlines() if ln.startswith("{")]
        problems, kinds = S.check_stream(out)
        tap.ok(out and not problems and "map" in kinds, "T-BRG-033 -e - writes events to standard output",
               problems[:5])

        # no -e: no event output, and bad specs are refused
        p = subprocess.run([binary, "-c", cf, "-n", "-D", "-e", "serial:/dev/ser1:115200"],
                           capture_output=True, timeout=10)
        tap.ok(p.returncode == 1 and b"not implemented" in p.stderr,
               "T-BRG-033 serial: is refused as not implemented")
        p = subprocess.run([binary, "-c", cf, "-n", "-D", "-e", "carrier:pigeon"],
                           capture_output=True, timeout=10)
        tap.ok(p.returncode == 1, "T-BRG-033 an invalid spec is refused")
    return tap.finish()


if __name__ == "__main__":
    sys.exit(main())
