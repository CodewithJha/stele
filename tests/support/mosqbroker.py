# SPDX-License-Identifier: Apache-2.0
"""Real Mosquitto as a test broker, with the same observation interface as minibroker.Broker.

Mosquitto is run from a copy of tests/support/mosquitto-test.conf. What the tests know about the
broker comes from two independent sources that are not Stele code: the broker's own packet log
(log_type all: CONNECT with protocol level, clean flag and keepalive, SUBSCRIBE, PUBLISH with
QoS, retain flag and packet id, PUBACK), and a mosquitto_sub observer that prints every message
with its payload in hex. A fresh mosquitto_sub (snapshot()) reads the retained state back the way
any other subscriber would. Messages are injected with mosquitto_pub.
"""
import os
import re
import shutil
import signal
import socket
import subprocess
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CONF = os.path.join(HERE, "mosquitto-test.conf")
EXTRA_DIRS = ["/usr/sbin", "/usr/local/sbin", "/usr/local/bin", "/usr/bin", "/sbin", "/opt/homebrew/sbin"]
OBSERVER = "stele-test-observer"
INJECTOR = "stele-test-injector"


def find_tool(name):
    p = shutil.which(name)
    if p:
        return p
    for d in EXTRA_DIRS:
        f = os.path.join(d, name)
        if os.access(f, os.X_OK):
            return f
    return None


def find_mosquitto():
    """(mosquitto, mosquitto_sub, mosquitto_pub) or None when any of the three is missing."""
    t = tuple(find_tool(n) for n in ("mosquitto", "mosquitto_sub", "mosquitto_pub"))
    return t if all(t) else None


def version():
    m = find_tool("mosquitto")
    if not m:
        return None
    out = subprocess.run([m, "-h"], capture_output=True, text=True).stdout
    return out.splitlines()[0].strip() if out else None


def wait_port(port, timeout=10.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        try:
            socket.create_connection(("127.0.0.1", port), 0.3).close()
            return True
        except OSError:
            time.sleep(0.1)
    return False


class MosqBroker:
    """bridge_client: the MQTT client id of the bridge under test (log lines of other clients are
    not reported). prefix: topics under it are what the observer subscribes to."""

    def __init__(self, port, workdir, host="0.0.0.0", bridge_client="stele-brg", prefix="stele"):
        self.tools = find_mosquitto()
        if not self.tools:
            raise RuntimeError("mosquitto is not installed")
        self.port, self.workdir, self.host = port, workdir, host
        self.client, self.prefix = bridge_client, prefix
        self.hold_acks = False
        self.proc = self.obs = None
        self.seen = []                  # observer messages: dicts topic, qos, payload
        self.obs_raw = []               # observer lines as printed (for the evidence log)
        self._lock = threading.Lock()
        self._used = {}
        os.makedirs(workdir, exist_ok=True)
        n = 1
        while os.path.exists("%s/mosquitto-%d.log" % (workdir, n)):
            n += 1
        self.logpath = "%s/mosquitto-%d.log" % (workdir, n)

    def start(self):
        text = open(CONF).read()
        text = text.replace("listener 1883 0.0.0.0", "listener %d %s" % (self.port, self.host))
        text = text.replace("log_dest stderr", "log_dest file %s" % self.logpath)
        cf = self.logpath[:-4] + ".conf"
        open(cf, "w").write(text)
        self.proc = subprocess.Popen([self.tools[0], "-c", cf], stdout=subprocess.DEVNULL,
                                     stderr=subprocess.DEVNULL)
        if not wait_port(self.port):
            raise RuntimeError("mosquitto did not start (see %s)" % self.logpath)
        self.obs = subprocess.Popen(
            [self.tools[1], "-h", "127.0.0.1", "-p", str(self.port), "-i", OBSERVER, "-q", "1", "-v",
             "-t", self.prefix + "/#", "-F", "%t|%q|%x"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            text=True)
        threading.Thread(target=self._read_obs, args=(self.obs,), daemon=True).start()
        end = time.monotonic() + 5
        while time.monotonic() < end and OBSERVER + " 1 " + self.prefix + "/#" not in open(self.logpath).read():
            time.sleep(0.05)
        return self

    def _read_obs(self, p):
        for line in p.stdout:
            line = line.rstrip("\n")
            parts = line.split("|", 2)
            if len(parts) != 3:
                continue
            with self._lock:
                self.obs_raw.append(line)
                self.seen.append({"topic": parts[0], "qos": int(parts[1]), "payload": bytes.fromhex(parts[2])})

    def stop(self):
        for p in (self.obs, self.proc):
            if p and p.poll() is None:
                p.send_signal(signal.SIGCONT)
                p.terminate()
        for p in (self.obs, self.proc):
            if p:
                try:
                    p.wait(5)
                except subprocess.TimeoutExpired:
                    p.kill()
                    p.wait()
        self.obs = self.proc = None

    # --- PUBACK withholding: the broker process is stopped, so it reads nothing and answers nothing
    @property
    def hold_acks(self):
        return self._hold

    @hold_acks.setter
    def hold_acks(self, v):
        self._hold = v
        if getattr(self, "proc", None) and self.proc.poll() is None:
            self.proc.send_signal(signal.SIGSTOP if v else signal.SIGCONT)

    def release_acks(self):
        self.hold_acks = False

    # --- the broker's packet log
    def _parse_log(self):
        out, pending_sub = [], None
        try:
            lines = open(self.logpath, errors="replace").read().splitlines()
        except OSError:
            return out
        for ln in lines:
            ts, _, msg = ln.partition(": ")
            if msg.startswith("\t") and pending_sub is not None:
                m = re.match(r"\t(\S+) \(QoS (\d)\)", msg)
                if m:
                    out.append({"type": "SUBSCRIBE", "dir": "in", "topic": m.group(1), "qos": int(m.group(2)),
                                "client": pending_sub})
                continue
            pending_sub = None
            m = re.match(r"New client connected from \S+ as (\S+) \(p(\d), c(\d), k(\d+)\)", msg)
            if m and m.group(1) == self.client:
                out.append({"type": "CONNECT", "dir": "in", "client": m.group(1), "level": int(m.group(2)) + 2,
                            "clean": int(m.group(3)), "keepalive": int(m.group(4)), "t": int(ts)})
                continue
            m = re.match(r"Received SUBSCRIBE from (\S+)", msg)
            if m:
                pending_sub = m.group(1) if m.group(1) == self.client else None
                continue
            m = re.match(r"(Received|Sending) PUBLISH (?:from|to) (\S+) \(d(\d), q(\d), r(\d), m(\d+), '([^']*)', "
                         r"\.\.\. \((\d+) bytes\)\)", msg)
            if m and m.group(2) == self.client:
                out.append({"type": "PUBLISH", "dir": "in" if m.group(1) == "Received" else "out",
                            "qos": int(m.group(4)), "retain": m.group(5) == "1", "pid": int(m.group(6)),
                            "topic": m.group(7), "len": int(m.group(8)), "t": int(ts)})
                continue
            m = re.match(r"(Received|Sending) PUBACK (?:from|to) (\S+)", msg)
            if m and m.group(2) == self.client:
                out.append({"type": "PUBACK", "dir": "in" if m.group(1) == "Received" else "out", "t": int(ts)})
                continue
            m = re.match(r"Received DISCONNECT from (\S+)", msg)
            if m and m.group(1) == self.client:
                out.append({"type": "DISCONNECT", "dir": "in", "t": int(ts)})
        return out

    def _attach_payloads(self, entries):
        """Give each PUBLISH received from the bridge the payload the observer saw for it: the n-th
        broker-logged publish on a topic is the n-th observer message on that topic (QoS 1 delivery
        keeps the order). Publishes whose payload has not arrived yet are left out of the result."""
        with self._lock:
            seen = list(self.seen)
        by_topic = {}
        for s in seen:
            by_topic.setdefault(s["topic"], []).append(s)
        counts, res = {}, []
        for e in entries:
            if e["type"] == "PUBLISH" and e["dir"] == "in":
                i = counts.get(e["topic"], 0)
                lst = by_topic.get(e["topic"], [])
                if i >= len(lst):
                    continue
                counts[e["topic"]] = i + 1
                e = dict(e, payload=lst[i]["payload"], obs_qos=lst[i]["qos"])
            res.append(e)
        return res

    @property
    def log(self):
        return self._attach_payloads(self._parse_log())

    def mark(self):
        return len(self.log)

    def publishes(self, direction="in", topic=None, since=0):
        end = time.monotonic() + 1.0
        while True:
            raw = [e for e in self._parse_log()]
            ents = self._attach_payloads(raw)
            if len(ents) == len(raw) or time.monotonic() > end:
                break
            time.sleep(0.05)
        return [e for e in ents[since:] if e["type"] == "PUBLISH" and e["dir"] == direction
                and (topic is None or e["topic"] == topic)]

    @property
    def retained(self):
        """State left on the broker by the bridge's retained publishes, from the packet log (zero-length
        retained payload deletes). snapshot() checks it against what a new subscriber receives."""
        r = {}
        for e in self._attach_payloads(self._parse_log()):
            if e["type"] == "PUBLISH" and e["dir"] == "in" and e["retain"]:
                if e["payload"] == b"":
                    r.pop(e["topic"], None)
                else:
                    r[e["topic"]] = e["payload"]
        return r

    def snapshot(self, wait=1.5):
        """Retained messages as a new subscriber receives them (retain flag set on delivery)."""
        out = subprocess.run([self.tools[1], "-h", "127.0.0.1", "-p", str(self.port), "-i", "stele-test-snapshot",
                              "-v", "-t", self.prefix + "/#", "-F", "%t|%r|%x", "-W", str(int(wait + 0.99))],
                             capture_output=True, text=True, timeout=30).stdout
        r = {}
        for line in out.splitlines():
            t, fl, x = line.split("|", 2)
            if fl == "1":
                r[t] = bytes.fromhex(x)
        return r

    def inject(self, topic, payload, qos=1):
        """mosquitto_pub from another client. Returns how many copies the broker delivered to the bridge."""
        before = len([e for e in self._parse_log() if e["type"] == "PUBLISH" and e["dir"] == "out"
                      and e["topic"] == topic])
        subprocess.run([self.tools[2], "-h", "127.0.0.1", "-p", str(self.port), "-i", INJECTOR, "-q", str(qos),
                        "-t", topic, "-m", payload if isinstance(payload, str) else payload.decode()],
                       check=True, timeout=30, capture_output=True)
        end = time.monotonic() + 3
        while time.monotonic() < end:
            n = len([e for e in self._parse_log() if e["type"] == "PUBLISH" and e["dir"] == "out"
                     and e["topic"] == topic]) - before
            if n:
                return n
            time.sleep(0.1)
        return 0
