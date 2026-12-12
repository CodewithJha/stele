#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Target tests T-BRG-001 to T-BRG-008: stele-bridge on the QNX guest against tests/support/minibroker.py.

The broker runs on this host and listens on all interfaces; the guest reaches it at 10.0.2.2 (QEMU
user-mode networking). The guest is driven over ssh. Run after booting a qnx/build-image.sh image:
  tests/conformance/brg_target.py [--port 2222] [--key KEY] [--broker-port 18830] [--log FILE]
With --broker mosquitto (needs Mosquitto 2.x on this host, found by tests/support/mosqbroker.py) the
same tests run against a real Mosquitto started from tests/support/mosquitto-test.conf on port 1883
(--broker-port) and observed with mosquitto_sub, mosquitto_pub and the broker's own packet log.
Prints TAP. Expected values come from this script (what it writes, and the topics and payloads
BRIDGES.md prescribes), not from the bridge.
"""
import argparse
import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "support"))
from minibroker import Broker  # noqa: E402
import mosqbroker  # noqa: E402
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "py"))
import stele_schema as S  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--port", type=int, default=2222)
ap.add_argument("--key", default=os.path.expanduser("~/.ssh/stele_vm_key"))
ap.add_argument("--broker", choices=("minibroker", "mosquitto"), default="minibroker")
ap.add_argument("--broker-port", type=int, default=None, help="default 18830, or 1883 with --broker mosquitto")
ap.add_argument("--log", default=None, help="write the packet log and bridge events here")
ap.add_argument("--event-port", type=int, default=18831, help="T-BRG-033: UDP port of the event listener")
ap.add_argument("--long", action="store_true", help="T-BRG-007: wait through the 30 s backoff step")
args = ap.parse_args()
MOSQ = args.broker == "mosquitto"
if args.broker_port is None:
    args.broker_port = 1883 if MOSQ else 18830
workdir = None

PREFIX = "stele/brg"
ST = PREFIX + "/state/"
SET = PREFIX + "/set/"
results = []
logf = open(args.log, "w") if args.log else None


def note(msg):
    print("# " + msg, flush=True)
    if logf:
        logf.write("# " + msg + "\n")


def guest(cmd, timeout=60):
    r = subprocess.run(["ssh", "-i", args.key, "-p", str(args.port), "-o", "StrictHostKeyChecking=no",
                        "-o", "UserKnownHostsFile=/dev/null", "-o", "LogLevel=ERROR",
                        "-o", "ConnectTimeout=10", "root@127.0.0.1", cmd],
                       capture_output=True, text=True, timeout=timeout, stdin=subprocess.DEVNULL)
    return r.stdout


def wait(cond, timeout, step=0.2):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        v = cond()
        if v:
            return v
        time.sleep(step)
    return cond()


class LogStats:
    """Counters of the bridge's last "br" log line (stele-bridge -v writes one on every state change).
    T-BRG-033 reads the bridge's own event stream; the other tests read the counters from its log."""

    def last_br(self):
        for line in reversed(guest("cat /tmp/brg.log").splitlines()):
            if " br state=" in line:
                d = {}
                for kv in line.split(" br ", 1)[1].split():
                    if "=" in kv:
                        k, v = kv.split("=", 1)
                        d[k] = int(v) if v.isdigit() else v
                return d
        return {}


ev = LogStats()


class Refuser:
    """Accepts TCP connections and closes them at once, noting the time: the broker is 'up' for the
    network but never answers, so the bridge's connection attempts can be timed from outside."""

    def __init__(self, port):
        self.s = socket.socket()
        self.s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.s.bind(("0.0.0.0", port))
        self.s.listen(8)
        self.times = []
        threading.Thread(target=self._loop, daemon=True).start()

    def _loop(self):
        while True:
            try:
                c, _ = self.s.accept()
            except OSError:
                return
            self.times.append(time.monotonic())
            c.close()

    def stop(self):
        try:
            self.s.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.s.close()


broker = None


def new_broker():
    global broker, workdir
    if broker:
        broker.stop()
    if MOSQ:
        if not workdir:
            workdir = tempfile.mkdtemp(prefix="stele-brg-mosq-")
        broker = mosqbroker.MosqBroker(args.broker_port, workdir, bridge_client="stele-brg").start()
    else:
        broker = Broker(args.broker_port).start()
    return broker


def snapshot_ok(why, label):
    """Mosquitto only: what a new mosquitto_sub receives as retained state must equal the retained
    state worked out from the broker's packet log."""
    if not MOSQ:
        return
    snap = {k: v for k, v in broker.snapshot().items() if k.startswith(ST)}
    mine = {k: v for k, v in broker.retained.items() if k.startswith(ST)}
    if snap != mine:
        why.append("%s: retained state seen by a new mosquitto_sub differs from the packet log: %r vs %r" %
                   (label, snap, mine))


def dump_log(title):
    if not logf:
        return
    logf.write("## %s: broker packets\n" % title)
    for e in broker.log:
        d = dict(e)
        if isinstance(d.get("payload"), bytes):
            d["payload"] = d["payload"].decode("utf-8", "replace")
        logf.write(json.dumps(d) + "\n")
    if MOSQ:
        logf.write("## %s: mosquitto_sub -v observer (topic|qos|payload hex)\n" % title)
        logf.write("\n".join(broker.obs_raw) + "\n")
        logf.write("## %s: the same messages as mosquitto_sub -v prints them (topic payload)\n" % title)
        for line in broker.obs_raw:
            t, _, x = line.split("|", 2)
            logf.write("%s %s\n" % (t, bytes.fromhex(x).decode("utf-8", "replace")))
        logf.write("## %s: mosquitto log\n%s\n" % (title, open(broker.logpath, errors="replace").read()))
    logf.write("## %s: bridge log\n%s\n" % (title, guest("cat /tmp/brg.log")))
    logf.flush()


def conf(qos=1, inbound=True, events=None, mixed=False):
    c = """[bridge]
mount = /pps
label = brg
""" + ("events = %s\n" % events if events else "") + """

[export]
path = /pps/brg/out/**

[mqtt]
broker = 10.0.2.2:%d
client_id = stele-brg
prefix = %s
qos = %d
retain = yes
keepalive = 30
""" % (args.broker_port, PREFIX, qos)
    if mixed:
        c = c.replace("path = /pps/brg/out/**", "object = /pps/brg/mix/status")
        c += "\n[inbound]\nallow = /pps/brg/mix/control enc=n\n"
    elif inbound:
        c += "\n[inbound]\nallow = /pps/brg/in/control enc=n\n"
    return c


def start_bridge(qos=1, inbound=True, events=None, mixed=False):
    stop_bridge()
    guest("cat > /tmp/brg.conf <<'EOF'\n%sEOF\n" % conf(qos, inbound, events, mixed))
    guest("( sh -c 'echo $$ > /tmp/brg.pid; exec /system/bin/stele-bridge -D -v -c /tmp/brg.conf "
          "' > /tmp/brg.log 2>&1 < /dev/null & ) ; sleep 1; cat /tmp/brg.pid")


def stop_bridge():
    guest("for p in $(pidin -p stele-bridge -F '%a' | tail -n +2); do slay -s TERM $p; done >/dev/null 2>&1; "
          "rm -f /tmp/brg.pid; sleep 0.5; true")


def reset_tree(files):
    """files: {"out/status": "temp_c:n:22.0\\nmode::auto\\n", ...}"""
    guest("rm -rf /pps/brg 2>/dev/null; mkdir /pps/brg /pps/brg/out /pps/brg/in /pps/brg/mix")
    for path, content in files.items():
        guest("printf '%s' > /pps/brg/%s" % (content, path))


def tap(name, ok, why=""):
    results.append(ok)
    line = "%s %d - %s" % ("ok" if ok else "not ok", len(results), name)
    print(line, flush=True)
    if logf:
        logf.write(line + "\n")
    if why and not ok:
        for ln in str(why).splitlines():
            note(ln)


def retained_text(topic):
    v = broker.retained.get(topic)
    return None if v is None else v.decode("utf-8", "replace")


def first_connect_ok():
    return bool(wait(lambda: [e for e in broker.log if e["type"] == "CONNECT"], 30))


# ------------------------------------------------------------------------------------------------
print("TAP version 13", flush=True)
note("broker %s on port %d, bridge on the guest at 10.0.2.2:%d" % (
    mosqbroker.version() if MOSQ else "minibroker (not Mosquitto)", args.broker_port, args.broker_port))


def t001():
    stop_bridge()
    new_broker()
    reset_tree({"out/status": "temp_c:n:22.0\nmode::auto\n", "in/control": "setpoint_c:n:20.0\n"})
    start_bridge(qos=1)
    why = []
    if not first_connect_ok():
        return False, "no CONNECT: " + guest("cat /tmp/brg.log")
    c = [e for e in broker.log if e["type"] == "CONNECT"][0]
    if c["client"] != "stele-brg" or c["level"] != 4 or c["keepalive"] != 30:
        why.append("CONNECT fields: %r" % c)
    wait(lambda: retained_text(ST + "brg/out/status/temp_c") == "22.0" and
         retained_text(ST + "brg/out/status/mode") == "auto", 15)
    for t, want in (("temp_c", "22.0"), ("mode", "auto")):
        got = retained_text(ST + "brg/out/status/" + t)
        if got != want:
            why.append("retained %s: expected %r got %r" % (t, want, got))
    for e in broker.publishes("in", ST + "brg/out/status/temp_c"):
        if not e["retain"]:
            why.append("PUBLISH without the retain flag: %r" % e)
    m = broker.mark()
    t0 = time.monotonic()
    guest("printf 'temp_c:n:23.5\\n' >> /pps/brg/out/status")
    if not wait(lambda: retained_text(ST + "brg/out/status/temp_c") == "23.5", 10):
        why.append("change not published: retained %r" % retained_text(ST + "brg/out/status/temp_c"))
    note("change visible on the broker after %.2f s (includes the ssh round trip)" % (time.monotonic() - t0))
    new = broker.publishes("in", ST + "brg/out/status/temp_c", m)
    if not new or not new[-1]["retain"] or new[-1]["payload"] != b"23.5":
        why.append("publication of the change: %r" % new)
    # the status topic is also retained by the bridge
    note("retained topics: %s" % sorted(broker.retained))
    snapshot_ok(why, "T-BRG-001")
    dump_log("T-BRG-001")
    return not why, "\n".join(why)


def t002():
    stop_bridge()
    new_broker()
    reset_tree({"out/status": "temp_c:n:22.0\nmode::auto\n"})
    start_bridge(qos=0)
    why = []
    if not wait(lambda: retained_text(ST + "brg/out/status/temp_c") == "22.0", 30):
        return False, "no publication: " + guest("cat /tmp/brg.log")
    guest("printf 'temp_c:n:24.0\\n' >> /pps/brg/out/status")
    wait(lambda: retained_text(ST + "brg/out/status/temp_c") == "24.0", 10)
    pubs = [e for e in broker.publishes("in") if e["topic"].startswith(ST)]
    if len(pubs) < 3:
        why.append("expected at least 3 state publications, saw %d" % len(pubs))
    for e in pubs:
        if e["qos"] != 0 or e["pid"] != 0 or not e["retain"]:
            why.append("QoS 0 expected, with retain: %r" % e)
            break
    if retained_text(ST + "brg/out/status/temp_c") != "24.0":
        why.append("retained temp_c %r" % retained_text(ST + "brg/out/status/temp_c"))
    dump_log("T-BRG-002")
    return not why, "\n".join(why)


def t003():
    stop_bridge()
    new_broker()
    reset_tree({"out/status": "temp_c:n:22.0\n"})
    start_bridge(qos=1)
    why = []
    if not wait(lambda: retained_text(ST + "brg/out/status/temp_c") == "22.0", 30):
        return False, "no publication"
    pubs = broker.publishes("in", ST + "brg/out/status/temp_c")
    if not pubs or pubs[0]["qos"] != 1 or pubs[0]["pid"] == 0:
        why.append("QoS 1 with a packet id expected: %r" % pubs)
    if not wait(lambda: ev.last_br().get("acked", 0) >= 1, 5):
        why.append("bridge did not count the PUBACK: %r" % ev.last_br())
    # window: hold the PUBACKs, write 30 attributes, expect exactly 16 on the wire
    guest("printf '' > /pps/brg/out/big")
    m = broker.mark()
    broker.hold_acks = True
    body = "".join("a%02d::v%d\\n" % (i, i) for i in range(30))
    guest("printf '%s' >> /pps/brg/out/big" % body)
    if MOSQ:
        # Mosquitto is stopped (SIGSTOP), so it logs nothing while the window is full: the window is
        # read from the bridge's own inflight counter, and the 30 publishes are counted after SIGCONT.
        wait(lambda: ev.last_br().get("inflight") == 16, 20)
        time.sleep(4)
        inf = ev.last_br().get("inflight")
        if inf != 16:
            why.append("with Mosquitto stopped the bridge should report inflight=16, reports %r" % inf)
    else:
        wait(lambda: len(broker.publishes("in", None, m)) >= 16, 20)
        time.sleep(4)
        seen = broker.publishes("in", None, m)
        pids = {e["pid"] for e in seen}
        if len(seen) != 16 or len(pids) != 16:
            why.append("with PUBACKs held expected 16 distinct unacked PUBLISH, saw %d (%d ids)" %
                       (len(seen), len(pids)))
        inf = ev.last_br().get("inflight")
    note("bridge reports inflight=%s with the window full" % inf)
    broker.release_acks()
    ok_all = wait(lambda: all(retained_text(ST + "brg/out/big/a%02d" % i) == "v%d" % i for i in range(30)), 20)
    if not ok_all:
        why.append("after releasing the PUBACKs not all 30 attributes arrived: %d of 30" %
                   sum(1 for i in range(30) if ("%sbrg/out/big/a%02d" % (ST, i)) in broker.retained))
    seen2 = broker.publishes("in", None, m)
    if len(seen2) != 30:
        why.append("expected 30 publications in total, saw %d" % len(seen2))
    snapshot_ok(why, "T-BRG-003")
    dump_log("T-BRG-003")
    return not why, "\n".join(why)


def t004():
    stop_bridge()
    new_broker()
    reset_tree({"out/status": "temp_c:n:22.0\nmode::auto\n"})
    start_bridge(qos=1)
    why = []
    if not wait(lambda: retained_text(ST + "brg/out/status/mode") == "auto", 30):
        return False, "no publication"
    m = broker.mark()
    guest("printf -- '-mode\\n' >> /pps/brg/out/status")
    if not wait(lambda: (ST + "brg/out/status/mode") not in broker.retained, 10):
        why.append("retained mode still %r" % retained_text(ST + "brg/out/status/mode"))
    dele = broker.publishes("in", ST + "brg/out/status/mode", m)
    if not dele or dele[-1]["payload"] != b"" or not dele[-1]["retain"]:
        why.append("zero-length retained publication expected: %r" % dele)
    if retained_text(ST + "brg/out/status/temp_c") != "22.0":
        why.append("temp_c must be untouched: %r" % retained_text(ST + "brg/out/status/temp_c"))
    snapshot_ok(why, "T-BRG-004")
    dump_log("T-BRG-004")
    return not why, "\n".join(why)


def obj(path):
    return guest("cat /pps/brg/%s" % path)


def t005():
    stop_bridge()
    new_broker()
    reset_tree({"out/status": "temp_c:n:22.0\n", "in/control": "setpoint_c:n:20.0\n"})
    start_bridge(qos=1)
    why = []
    subs = wait(lambda: [e for e in broker.log if e["type"] == "SUBSCRIBE"], 30)
    if not subs or subs[0]["topic"] != SET + "#":
        why.append("expected a subscription to %s#, saw %r" % (SET, subs))
    m = broker.mark()
    n = broker.inject(SET + "brg/in/control/setpoint_c", "21.5", qos=1)
    if n != 1:
        why.append("message reached %d subscribers" % n)
    got = wait(lambda: "setpoint_c:n:21.5" in obj("in/control"), 10)
    if not got:
        why.append("object after the inbound message: %r" % obj("in/control"))
    ack = wait(lambda: [e for e in broker.log[m:] if e["type"] == "PUBACK" and e["dir"] == "in"], 5)
    if not ack:
        why.append("the bridge did not acknowledge the inbound QoS 1 message")
    if not wait(lambda: ev.last_br().get("inbound", 0) >= 1, 5):
        why.append("inbound counter: %r" % ev.last_br().get("inbound"))
    dump_log("T-BRG-005")
    return not why, "\n".join(why)


def t006():
    stop_bridge()
    new_broker()
    reset_tree({"out/status": "temp_c:n:22.0\n", "in/control": "setpoint_c:n:20.0\n"})
    start_bridge(qos=1)
    why = []
    if not wait(lambda: [e for e in broker.log if e["type"] == "SUBSCRIBE"], 30):
        return False, "no subscription"
    before = obj("out/status")
    base = ev.last_br().get("rejected", 0)
    broker.inject(SET + "brg/out/status/temp_c", "99", qos=1)       # exported, not allowlisted
    broker.inject(SET + "brg/other/thing/x", "1", qos=1)             # not in /pps at all
    broker.inject(SET + "brg/in/control/setpoint_c", "5\nsecret::x", qos=1)   # newline in payload
    time.sleep(3)
    if not wait(lambda: ev.last_br().get("rejected", 0) >= base + 3, 10):
        why.append("rejected counter: %r (was %r), expected +3" % (ev.last_br().get("rejected"), base))
    if obj("out/status") != before:
        why.append("status changed: %r -> %r" % (before, obj("out/status")))
    c = obj("in/control")
    if "99" in c or "secret" in c or "setpoint_c:n:20.0" not in c:
        why.append("control changed: %r" % c)
    note("last br event: %s" % json.dumps(ev.last_br()))
    dump_log("T-BRG-006")
    return not why, "\n".join(why)


def t007_008():
    stop_bridge()
    new_broker()
    state = {"out/status": "temp_c:n:22.0\nmode::auto\n", "out/zone": "temp_c:n:20.8\n"}
    reset_tree(state)
    start_bridge(qos=1)
    why7, why8 = [], []
    if not wait(lambda: retained_text(ST + "brg/out/zone/temp_c") == "20.8", 30):
        return (False, "no publication"), (False, "no publication")
    rc0 = ev.last_br().get("reconnects", 0)
    broker.stop()
    ref = Refuser(args.broker_port)       # reachable, but it closes every connection
    t_down = time.monotonic()
    outage = 80 if args.long else 40
    note("broker down (%s); waiting %d s" % (
        "Mosquitto stopped, a listener that accepts and closes in its place" if MOSQ
        else "connections accepted and closed", outage))
    time.sleep(outage)
    ref.stop()
    t = [x - t_down for x in ref.times]
    note("connection attempts seen at (s after the outage began): %s" % [round(x, 1) for x in t])
    base = [1, 2, 4, 8, 16, 30]
    need = 6 if args.long else 5
    if len(t) < need:
        why7.append("expected at least %d connection attempts, saw %d" % (need, len(t)))
    prev = 0.0
    for i, x in enumerate(t[:len(base)]):
        gap = x - prev
        b = base[i]
        if not b * 0.8 - 0.3 <= gap <= b * 1.2 + 2.5:
            why7.append("gap before attempt %d: %.1f s, schedule %d s (+/-20%%, 2.5 s allowed for the guest)" %
                        (i + 1, gap, b))
        prev = x
    new_broker()                                  # a broker that restarted without retained messages
    t_up = time.monotonic()
    note("broker restarted %.0f s after it went down" % (t_up - t_down))
    if not wait(lambda: [e for e in broker.log if e["type"] == "CONNECT"], 45):
        why7.append("the bridge did not reconnect within 45 s after the broker came back")
    else:
        note("bridge connected %.1f s after the broker came back" % (t_up and (time.monotonic() - t_up)))
    want = {ST + "brg/out/status/temp_c": "22.0", ST + "brg/out/status/mode": "auto",
            ST + "brg/out/zone/temp_c": "20.8"}
    wait(lambda: all(retained_text(t) == v for t, v in want.items()), 20)
    for t, v in want.items():
        if retained_text(t) != v:
            why8.append("after reconnect %s: expected %r got %r" % (t, v, retained_text(t)))
    extra = sorted(t for t in broker.retained if t.startswith(ST) and t not in want)
    if extra:
        why8.append("unexpected retained topics: %s" % extra)
    st = ev.last_br()
    if st.get("reconnects", 0) < rc0 + 1:
        why8.append("reconnects counter %r (was %r)" % (st.get("reconnects"), rc0))
    snapshot_ok(why8, "T-BRG-008")
    dump_log("T-BRG-007/008")
    return (not why7, "\n".join(why7)), (not why8, "\n".join(why8))


def t033():
    """The bridge's own event stream, guest to host over QEMU user networking (D-85, D-91)."""
    stop_bridge()
    new_broker()
    reset_tree({"out/status": "temp_c:n:22.0\nmode::auto\n"})
    us = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    us.bind(("0.0.0.0", args.event_port))
    us.settimeout(0.5)
    start_bridge(events="udp:10.0.2.2:%d" % args.event_port)
    dgrams, evs = [], []
    end = time.monotonic() + 40
    while time.monotonic() < end:
        try:
            data = us.recv(4096)
            dgrams.append(data.decode("utf-8"))
            evs.append(S.parse(dgrams[-1]))
        except socket.timeout:
            pass
        if (any(e["k"] == "br" and e["state"] == "connected" and e["published"] >= 2 for e in evs) and
                len([e for e in evs if e["k"] == "map"]) >= 2):
            break
    stop_bridge()
    time.sleep(1)
    try:
        while True:
            dgrams.append(us.recv(4096).decode("utf-8"))
            evs.append(S.parse(dgrams[-1]))
    except socket.timeout:
        pass
    us.close()
    why = []
    problems, kinds = S.check_stream(dgrams)
    why += problems[:10]
    note("T-BRG-033: %d datagrams from the guest, kinds %s, largest %d bytes" %
         (len(dgrams), sorted(kinds), max([len(x.encode()) for x in dgrams] or [0])))
    for x in dgrams:
        note("event: " + x)
    if not dgrams:
        why.append("no datagram arrived")
    if not kinds <= {"br", "map"}:
        why.append("unexpected kinds %s" % sorted(kinds))
    if any(e["src"] != "brg/bridge" for e in evs):
        why.append("src is not brg/bridge")
    if not any(e["k"] == "br" and e["state"] == "connected" and e["published"] >= 2 for e in evs):
        why.append("no br event with state connected and published >= 2")
    topics = {e["attr"]: e["topic"] for e in evs if e["k"] == "map" and e["p"] == "/pps/brg/out/status"}
    for a in ("temp_c", "mode"):
        if topics.get(a) != ST + "brg/out/status/" + a:
            why.append("map for %s: %r" % (a, topics.get(a)))
    if any("auto" in x or "22.0" in x for x in dgrams):
        why.append("an attribute value appears in a datagram")
    return not why, "\n".join(why)


def t034():
    """One directory with an exported object and an inbound object (D-92)."""
    stop_bridge()
    new_broker()
    reset_tree({"mix/status": "temp_c:n:22.0\n", "mix/control": "setpoint_c:n:20.0\n",
                "mix/other": "x:n:1\n"})
    start_bridge(mixed=True)
    why = []
    if not wait(lambda: retained_text(ST + "brg/mix/status/temp_c") == "22.0", 30):
        why.append("status/temp_c retained: %r" % retained_text(ST + "brg/mix/status/temp_c"))
    subs = wait(lambda: [e for e in broker.log if e["type"] == "SUBSCRIBE"], 30)
    if not subs or subs[0]["topic"] != SET + "#":
        why.append("expected a subscription to %s#, saw %r" % (SET, subs))
    guest("printf 'temp_c:n:23.5\\n' > /pps/brg/mix/status; printf 'setpoint_c:n:21.0\\n' > /pps/brg/mix/control; "
          "printf 'x:n:2\\n' > /pps/brg/mix/other")
    if not wait(lambda: retained_text(ST + "brg/mix/status/temp_c") == "23.5", 15):
        why.append("status/temp_c after a change: %r" % retained_text(ST + "brg/mix/status/temp_c"))
    time.sleep(2)
    extra = sorted(t for t in broker.retained if t.startswith(ST) and "/mix/" in t and "/mix/status/" not in t)
    if extra:
        why.append("topics of objects that are not exported: %s" % extra)
    n = broker.inject(SET + "brg/mix/control/setpoint_c", "19.5", qos=1)
    if n != 1:
        why.append("message reached %d subscribers" % n)
    if not wait(lambda: "setpoint_c:n:19.5" in obj("mix/control"), 10):
        why.append("control after the inbound message: %r" % obj("mix/control"))
    base = ev.last_br().get("rejected", 0)
    broker.inject(SET + "brg/mix/status/temp_c", "99", qos=1)       # exported object: not allowlisted
    broker.inject(SET + "brg/mix/other/x", "9", qos=1)              # same directory, not allowlisted
    if not wait(lambda: ev.last_br().get("rejected", 0) >= base + 2, 10):
        why.append("rejected counter: %r (was %r), expected +2" % (ev.last_br().get("rejected"), base))
    if "99" in obj("mix/status") or "x:n:9" in obj("mix/other"):
        why.append("a refused write reached /pps: %r %r" % (obj("mix/status"), obj("mix/other")))
    if [t for t in broker.retained if t.startswith(ST + "brg/mix/control")]:
        why.append("the inbound write was published on a state topic")
    dump_log("T-BRG-034")
    return not why, "\n".join(why)


def run(name, fn):
    try:
        ok, why = fn()
    except Exception as e:  # noqa: BLE001
        ok, why = False, "exception: %r" % (e,)
    tap(name, ok, why)


run("T-BRG-001 a change publishes a retained message on the state topic", t001)
run("T-BRG-002 QoS 0 publishing", t002)
run("T-BRG-003 QoS 1 publishing with PUBACK and a 16-message window", t003)
run("T-BRG-004 attribute deletion publishes a zero-length retained payload", t004)
run("T-BRG-005 allowlisted inbound message writes to /pps", t005)
run("T-BRG-006 non-allowlisted inbound message is rejected and counted", t006)
try:
    r7, r8 = t007_008()
except Exception as e:  # noqa: BLE001
    r7 = r8 = (False, "exception: %r" % (e,))
tap("T-BRG-007 broker restart: backoff schedule followed, reconnect succeeds", *r7)
tap("T-BRG-008 after reconnect every exported attribute is republished", *r8)

run("T-BRG-034 one directory with an exported object and an inbound object", t034)
run("T-BRG-033 the bridge sends its br and map events to the host over UDP", t033)

stop_bridge()
broker.stop()
print("1..%d" % len(results))
if logf:
    logf.close()
sys.exit(0 if all(results) else 1)
