#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""T-BRG-032: stele-bridge against a real Mosquitto broker (host).

Runs the real stele-bridge program (STELE_BRIDGE_BIN, or argv[1]) over plain files standing in for
/pps, against a Mosquitto process started from tests/support/mosquitto-test.conf. The broker is
observed from outside with mosquitto_sub (retained state as a new subscriber sees it, QoS of every
publish, zero-length payloads) and driven with mosquitto_pub (inbound writes); the broker's own
packet log supplies the CONNECT fields, retain flags and PUBACKs. Expected values come from this
script and BRIDGES.md, not from the bridge. TAP SKIP only when no mosquitto binary is found.
Set STELE_EVIDENCE=<dir> to keep the broker log and the observer capture there."""
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "support"))
import mosqbroker  # noqa: E402
from tap import Tap  # noqa: E402

ST = "stele/m32/state/"
SET = "stele/m32/set/"


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def wait(cond, timeout, step=0.1):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        v = cond()
        if v:
            return v
        time.sleep(step)
    return cond()


def append(path, text):
    with open(path, "a") as f:
        f.write(text)


def main():
    tap = Tap("bridge-mosquitto")
    binary = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("STELE_BRIDGE_BIN")
    if not mosqbroker.find_mosquitto():
        tap.skip("T-BRG-032 stele-bridge against a real mosquitto broker", "mosquitto is not installed")
        return tap.finish()
    if not binary:
        tap.skip("T-BRG-032 stele-bridge against a real mosquitto broker", "STELE_BRIDGE_BIN is not set")
        return tap.finish()
    print("# %s" % mosqbroker.version())
    with tempfile.TemporaryDirectory() as d:
        root = d + "/pps"
        os.makedirs(root + "/hvac")
        os.makedirs(root + "/ctl")
        for sub in ("hvac", "ctl"):
            open(root + "/%s/.all?delta" % sub, "w").close()
        status = root + "/hvac/status"
        delta = root + "/hvac/.all?delta"
        control = root + "/ctl/control"
        open(status, "w").write("@status\ntemp_c:n:22.0\nmode::auto\n")
        open(control, "w").write("@control\nsetpoint_c:n:20.0\n")
        port = free_port()
        cf = d + "/bridge.conf"
        open(cf, "w").write(
            "[bridge]\nmount = %s\nlabel = m32\n[export]\npath = %s/hvac/**\n"
            "[inbound]\nallow = %s/ctl/control enc=n\n"
            "[mqtt]\nbroker = 127.0.0.1:%d\nclient_id = stele-m32\nqos = 1\nretain = yes\nkeepalive = 5\n"
            % (root, root, root, port))
        broker = mosqbroker.MosqBroker(port, d + "/broker", host="127.0.0.1", bridge_client="stele-m32").start()
        bridge = None
        try:
            bridge = subprocess.Popen([binary, "-D", "-c", cf], stdout=subprocess.DEVNULL,
                                      stderr=subprocess.DEVNULL)
            t_temp, t_mode = ST + "hvac/status/temp_c", ST + "hvac/status/mode"

            # CONNECT as seen by Mosquitto
            conn = wait(lambda: [e for e in broker.log if e["type"] == "CONNECT"], 10)
            tap.ok(conn and conn[0]["level"] == 4 and conn[0]["clean"] == 1 and conn[0]["keepalive"] == 5,
                   "T-BRG-032 Mosquitto accepts the CONNECT: MQTT 3.1.1, clean session, keep alive 5",
                   [str(conn)])
            subs = wait(lambda: [e for e in broker.log if e["type"] == "SUBSCRIBE"], 10)
            tap.ok(subs and subs[0]["topic"] == SET + "#", "T-BRG-032 the bridge subscribes to " + SET + "#",
                   [str(subs)])

            # retained state, read back by a new subscriber
            wait(lambda: broker.snapshot(1).get(t_temp) == b"22.0", 10)
            snap = broker.snapshot()
            tap.ok(snap.get(t_temp) == b"22.0" and snap.get(t_mode) == b"auto",
                   "T-BRG-032 mosquitto_sub receives the exported attributes as retained messages",
                   ["snapshot: %r" % snap])
            tap.ok(snap.get("stele/m32/status") == b"online",
                   "T-BRG-032 the availability topic is retained as online", ["snapshot: %r" % snap])
            pubs = [e for e in broker.publishes("in", t_temp)]
            tap.ok(pubs and all(e["qos"] == 1 and e["retain"] and e["pid"] > 0 for e in pubs),
                   "T-BRG-032 the publish is QoS 1 with the retain flag and a packet id", [str(pubs)])
            tap.ok(wait(lambda: any(e["type"] == "PUBACK" and e["dir"] == "out" for e in broker.log), 5),
                   "T-BRG-032 Mosquitto acknowledges the QoS 1 publish")
            seen = [s for s in broker.seen if s["topic"] == t_temp]
            tap.ok(seen and seen[0]["payload"] == b"22.0" and seen[0]["qos"] == 1,
                   "T-BRG-032 the independent observer saw 22.0 at QoS 1", [str(seen)])

            # a change
            # the object file is kept equal to what a real PPS object would hold after each delta
            open(status, "w").write("@status\ntemp_c:n:23.5\nmode::auto\n")
            append(delta, "@status\ntemp_c:n:23.5\n")
            tap.ok(wait(lambda: broker.snapshot(1).get(t_temp) == b"23.5", 10),
                   "T-BRG-032 a change replaces the retained value (new subscriber sees 23.5)")
            tap.ok(broker.snapshot().get(t_mode) == b"auto", "T-BRG-032 an attribute that did not change is untouched")

            # deletion
            m = broker.mark()
            open(status, "w").write("@status\ntemp_c:n:23.5\n")
            append(delta, "@status\n-mode\n")
            tap.ok(wait(lambda: t_mode not in broker.snapshot(1), 10),
                   "T-BRG-032 deleting an attribute clears its retained message")
            dele = broker.publishes("in", t_mode, m)
            tap.ok(dele and dele[-1]["payload"] == b"" and dele[-1]["retain"],
                   "T-BRG-032 the deletion was a zero-length retained publish (Mosquitto log)", [str(dele)])
            tap.ok(any(s["topic"] == t_mode and s["payload"] == b"" for s in broker.seen),
                   "T-BRG-032 the observer saw the zero-length payload")

            # inbound
            n = broker.inject(SET + "ctl/control/setpoint_c", "21.5", qos=1)
            tap.ok(n == 1 and wait(lambda: "setpoint_c:n:21.5" in open(control).read(), 10),
                   "T-BRG-032 an allowlisted QoS 1 mosquitto_pub writes the attribute", [open(control).read()])
            tap.ok(wait(lambda: any(e["type"] == "PUBACK" and e["dir"] == "in" for e in broker.log), 5),
                   "T-BRG-032 the bridge acknowledged the inbound QoS 1 message (PUBACK received by Mosquitto)")
            before = open(status).read(), open(control).read()
            broker.inject(SET + "hvac/status/temp_c", "99", qos=1)
            broker.inject(SET + "ctl/control/setpoint_c", "5\nx::y", qos=1)
            broker.inject(SET + "ctl/other/a", "1", qos=1)
            time.sleep(1)
            tap.ok((open(status).read(), open(control).read()) == before and not os.path.exists(root + "/ctl/other"),
                   "T-BRG-032 messages outside the allowlist and with a newline are not written")
            tap.ok(not [t for t in broker.snapshot() if "/ctl/" in t],
                   "T-BRG-032 an inbound write is not published back on a state topic")

            # broker restart: stopped, started again without retained messages; the bridge reconnects and resyncs
            keep = dict((k, v) for k, v in broker.snapshot().items() if k.startswith(ST))
            broker.stop()
            time.sleep(1.5)
            broker = mosqbroker.MosqBroker(port, d + "/broker", host="127.0.0.1", bridge_client="stele-m32").start()
            tap.ok(wait(lambda: [e for e in broker.log if e["type"] == "CONNECT"], 20),
                   "T-BRG-032 after a broker restart the bridge reconnects")
            wait(lambda: broker.snapshot(1).get(t_temp) == b"23.5", 10)
            snap = broker.snapshot()
            tap.ok({k: v for k, v in snap.items() if k.startswith(ST)} == keep and keep,
                   "T-BRG-032 the restarted broker holds the same retained state again (resync)",
                   ["before %r" % keep, "after %r" % snap])

            # orderly stop
            rc = None
            bridge.send_signal(signal.SIGTERM)
            try:
                rc = bridge.wait(8)
            except subprocess.TimeoutExpired:
                bridge.kill()
            bridge = None
            tap.ok(rc == 0 and broker.snapshot().get("stele/m32/status") == b"offline",
                   "T-BRG-032 SIGTERM: exit 0 and the retained availability topic reads offline")
        finally:
            if bridge and bridge.poll() is None:
                bridge.kill()
                bridge.wait()
            broker.stop()
            ev = os.environ.get("STELE_EVIDENCE")
            if ev:
                os.makedirs(ev, exist_ok=True)
                for f in sorted(os.listdir(d + "/broker")):
                    if f.endswith(".log"):
                        shutil.copy(d + "/broker/" + f, ev)
                open(ev + "/observer.log", "w").write("\n".join(broker.obs_raw) + "\n")
    return tap.finish()


if __name__ == "__main__":
    sys.exit(main())
