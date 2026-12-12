# SPDX-License-Identifier: Apache-2.0
"""Harness for the headless-browser tests of stele-inspect: starts the real
server, drives Chrome through Playwright and computes expectations from the
recorded events in plain Python, independent of the page's own model.
Standard library plus the optional playwright package."""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SERVER = os.path.join(ROOT, "tools", "stele-inspect", "server.py")
sys.path.insert(0, os.path.join(ROOT, "tests", "py"))
THIN = "\u2009"


def find_browser():
    env = os.environ.get("STELE_CHROME")
    cands = [env] if env else []
    cands += ["/usr/bin/google-chrome", "/usr/bin/google-chrome-stable", "/usr/bin/chromium", "/usr/bin/chromium-browser"]
    for name in ("google-chrome", "chromium", "chromium-browser"):
        p = shutil.which(name)
        if p:
            cands.append(p)
    for c in cands:
        if c and os.path.exists(c):
            return c
    return None


def free_port(kind=socket.SOCK_STREAM):
    s = socket.socket(socket.AF_INET, kind)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def fmt_int(n):
    s = "{:,}".format(n).replace(",", THIN)
    return s


def read_recording(path):
    with open(path, encoding="utf-8") as f:
        lines = [json.loads(l) for l in f if l.strip()]
    return lines[0], lines[1:]


class Server:
    """A stele-inspect process, either replaying a file or listening on UDP."""

    def __init__(self, replay=None, label="t1"):
        self.http = free_port()
        self.udp = free_port(socket.SOCK_DGRAM)
        self.base = "http://127.0.0.1:%d" % self.http
        args = [sys.executable, SERVER, "--http", "127.0.0.1:%d" % self.http, "--label", label]
        if replay:
            args += ["--replay", replay, "--speed", "0"]
        else:
            args += ["--udp", "127.0.0.1:%d" % self.udp]
        self.proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.seq = {}
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        for _ in range(100):
            try:
                self.status()
                return
            except OSError:
                time.sleep(0.05)
        raise RuntimeError("server did not start")

    def status(self):
        with urllib.request.urlopen(self.base + "/api/status", timeout=2) as r:
            return json.load(r)

    def send(self, k, src="t1", t=1796810400.0, skip=0, **fields):
        """Sends one event datagram. skip leaves that many sequence numbers unused."""
        seq = self.seq.get(src, 0) + 1 + skip
        self.seq[src] = seq
        ev = {"v": 1, "src": src, "seq": seq, "t": t, "k": k}
        ev.update(fields)
        self.sock.sendto(json.dumps(ev).encode(), ("127.0.0.1", self.udp))

    def stop(self):
        self.sock.close()
        self.proc.terminate()
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()


class Page:
    def __init__(self, pw, browser, server, width=1440, height=900):
        self.server = server
        self.page = browser.new_page(viewport={"width": width, "height": height})
        self.errors = []
        self.page.on("pageerror", lambda e: self.errors.append(str(e)))
        self.page.on("console", lambda m: self.errors.append(m.text) if m.type == "error" else None)

    def open(self, route="board", expect=None, timeout=10):
        """Loads the UI and waits until the page has taken in expect events."""
        self.page.goto(self.server.base + "/#/" + route)
        if expect is not None:
            self.wait_events(expect, timeout)

    def wait_events(self, n, timeout=10):
        self.page.wait_for_function(
            "n => window.__stele && window.__stele.app.events.length + window.__stele.app.pending.length >= n && window.__stele.settled()",
            arg=n, timeout=timeout * 1000)

    def go(self, route):
        self.page.evaluate("r => { location.hash = '#/' + r }", route)
        self.page.wait_for_selector("#screen > *", timeout=5000)
        self.page.wait_for_timeout(450)


def make_temp_recording(events, t0=1796810400.0, label="t1"):
    fd, path = tempfile.mkstemp(suffix=".stelerec")
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write(json.dumps({"stelerec": 1, "label": label, "created": "2026-12-09T10:00:00Z",
                            "source": "stele-inspect-test", "t0": t0}) + "\n")
        for ev in events:
            f.write(json.dumps(ev) + "\n")
    return path
