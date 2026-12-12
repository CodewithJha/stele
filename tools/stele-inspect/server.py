#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""stele-inspect: host server of the Stele inspector.

Listens for the event stream over UDP, keeps the newest events in a ring
buffer, serves the web UI and the events (Server-Sent Events) on HTTP.
Standard library only, Python 3.10 or newer. docs/INSPECTOR-UI.md section 4."""
import argparse
import http.server
import ipaddress
import json
import mimetypes
import os
import secrets
import select
import socket
import socketserver
import sys
import threading
import time
import urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from store import DEFAULT_CAPACITY, EventStore, RecordingError, load_recording  # noqa: E402

STATIC = os.path.join(HERE, "static")
KEEPALIVE_S = 15
TOKEN_PLACEHOLDER = "__STELE_TOKEN__"
LABEL_PLACEHOLDER = "__STELE_LABEL__"
mimetypes.add_type("font/woff2", ".woff2")
mimetypes.add_type("text/javascript", ".js")


def parse_addr(text, default_host="0.0.0.0"):
    """'host:port', ':port' or 'port' -> (host, port). Raises ValueError."""
    host, sep, port = text.rpartition(":")
    if not sep:
        host, port = default_host, text
    host = host.strip("[]") or default_host
    p = int(port)
    if not 0 < p < 65536:
        raise ValueError("port out of range")
    return host, p


class UdpListener:
    """Receives datagrams on a UDP socket and hands each to the store."""

    def __init__(self, store, allow=None):
        self.store = store
        self.allow = set(allow or [])
        self._sock = None
        self._stop = threading.Event()
        self._thread = None
        self.address = None

    @staticmethod
    def _bind(host, port):
        fam = socket.AF_INET6 if ":" in host else socket.AF_INET
        s = socket.socket(fam, socket.SOCK_DGRAM)
        try:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8 * 1024 * 1024)
        except OSError:
            pass
        try:
            s.bind((host, port))
        except OSError:
            s.close()
            raise
        s.setblocking(False)
        return s

    def start(self, host, port):
        self._sock = self._bind(host, port)
        self.address = self._sock.getsockname()[:2]
        self._thread = threading.Thread(target=self._run, name="udp", daemon=True)
        self._thread.start()

    def rebind(self, host, port):
        """Moves the listener. The old socket stays when the new bind fails."""
        new = self._bind(host, port)
        old, self._sock = self._sock, new
        self.address = new.getsockname()[:2]
        if old:
            old.close()

    def _run(self):
        while not self._stop.is_set():
            s = self._sock
            try:
                r, _, _ = select.select([s], [], [], 0.2)
                if not r:
                    continue
                while True:
                    data, addr = s.recvfrom(65535)
                    if self.allow and addr[0] not in self.allow:
                        continue
                    self.store.add_raw(data)
            except BlockingIOError:
                continue
            except (OSError, ValueError):
                time.sleep(0.05)   # socket swapped by rebind() or closed

    def stop(self):
        self._stop.set()
        if self._sock:
            self._sock.close()


class FileReplayer:
    """Plays a .stelerec file through the store as if it were a live source.
    The server never sends anything back to a target."""

    def __init__(self, store, path, speed=1.0, loop=False):
        self.store = store
        self.header, self.events = load_recording(path)
        self.speed = speed
        self.loop = loop
        self.path = path
        self.played = 0
        self.done = threading.Event()
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, name="replay", daemon=True)

    def start(self):
        self._thread.start()

    def stop(self):
        self._stop.set()

    def _run(self):
        span = self.events[-1][0] if self.events else 0.0
        rounds = 0
        seq_span = {}
        for _, ev in self.events:
            seq_span[ev["src"]] = max(seq_span.get(ev["src"], 0), ev["seq"])
        while not self._stop.is_set():
            start = time.monotonic()
            for dt, ev in self.events:
                if self.speed > 0:
                    delay = start + dt / self.speed - time.monotonic()
                    if delay > 0 and self._stop.wait(delay):
                        return
                e = dict(ev)
                if rounds:
                    # later rounds continue the sequence and the clock
                    e["seq"] = ev["seq"] + rounds * seq_span[ev["src"]]
                    e["t"] = round(ev["t"] + rounds * (span + 0.01), 3)
                self.store.add(e)
                self.played += 1
            if not self.loop:
                break
            rounds += 1
        self.done.set()


class RecordFile:
    """--record: appends every event to a .stelerec file."""

    def __init__(self, path, label):
        self.f = open(path, "a", encoding="utf-8")
        self.label = label
        self.t0 = None
        self.base = label
        self.lock = threading.Lock()

    def __call__(self, ev):
        t = ev.get("t")
        if not isinstance(t, (int, float)):
            return
        with self.lock:
            if self.t0 is None:
                self.t0 = round(t, 3)
                self.base = ev.get("src", self.label).split("/")[0]
                created = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(self.t0))
                self.f.write(json.dumps({"stelerec": 1, "label": self.base,
                                         "created": created, "source": "stele-inspect",
                                         "t0": self.t0}, separators=(",", ":")) + "\n")
            out = {"dt": max(0.0, round(t - self.t0, 3)), "k": ev["k"]}
            for k, v in ev.items():
                if k not in ("v", "seq", "t", "k", "ri", "rt", "src"):
                    out[k] = v
            if ev.get("src", self.base) != self.base:
                out["src"] = ev["src"]
            self.f.write(json.dumps(out, separators=(",", ":")) + "\n")
            self.f.flush()


class Inspector:
    """Everything the HTTP handler needs."""

    def __init__(self, store, label="target", token=None):
        self.store = store
        self.label = label
        self.token = token or secrets.token_urlsafe(18)
        self.udp = None
        self.replayer = None
        self.http_addr = None
        self.lock = threading.Lock()

    def status(self):
        st = self.store.status()
        st["label"] = self.label
        st["udp"] = None if not self.udp or not self.udp.address else "%s:%d" % self.udp.address
        st["http"] = "%s:%d" % self.http_addr if self.http_addr else None
        st["receiving"] = st["last_event_age"] is not None and st["last_event_age"] < 5.0
        st["source"] = "replay" if self.replayer else "udp"
        if self.replayer:
            st["replay"] = {"file": os.path.basename(self.replayer.path),
                            "played": self.replayer.played, "total": len(self.replayer.events),
                            "done": self.replayer.done.is_set()}
        return st

    def apply_settings(self, body):
        """Applies a settings change. Returns (http status, json)."""
        if not isinstance(body, dict):
            return 400, {"error": "body must be a JSON object"}
        unknown = set(body) - {"label", "buffer", "udp"}
        if unknown:
            return 400, {"error": "unknown setting: " + ", ".join(sorted(unknown))}
        label, buf, udp = body.get("label"), body.get("buffer"), body.get("udp")
        if label is not None and (not isinstance(label, str) or not 0 < len(label) <= 64):
            return 400, {"error": "label must be 1 to 64 characters"}
        if buf is not None and (not isinstance(buf, int) or isinstance(buf, bool) or
                                not 100 <= buf <= 1000000):
            return 400, {"error": "buffer must be a number from 100 to 1000000"}
        if udp is not None:
            if not isinstance(udp, str):
                return 400, {"error": "udp must be host:port"}
            try:
                host, port = parse_addr(udp)
            except ValueError:
                return 400, {"error": "udp must be host:port"}
            if not self.udp:
                return 409, {"error": "no UDP listener in this run"}
            try:
                self.udp.rebind(host, port)
            except OSError as e:
                return 409, {"error": "Port %d is in use" % port if e.errno == 98
                             else "cannot listen on %s: %s" % (udp, e.strerror)}
        if label is not None:
            self.label = label
        if buf is not None:
            self.store.set_capacity(buf)
        return 200, self.status()


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "stele-inspect"
    sys_version = ""
    protocol_version = "HTTP/1.0"      # streams end by closing the connection

    def log_message(self, fmt, *args):
        if self.server.verbose:
            sys.stderr.write("stele-inspect: %s\n" % (fmt % args))

    # ---- helpers -----------------------------------------------------------

    def _send(self, code, body=b"", ctype="application/json", extra=None):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy",
                         "default-src 'self'; img-src 'self' data:; connect-src 'self'; "
                         "object-src 'none'; base-uri 'none'; frame-ancestors 'none'")
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def _json(self, code, obj):
        self._send(code, json.dumps(obj, separators=(",", ":")).encode())

    def _host_ok(self):
        """Refuse foreign Host headers when bound to loopback (DNS rebinding)."""
        if not self.server.loopback_only:
            return True
        host = self.headers.get("Host", "")
        name = host.rsplit(":", 1)[0].strip("[]") if not host.startswith("[") else host.split("]")[0][1:]
        return name in ("127.0.0.1", "localhost", "::1")

    # ---- routes ------------------------------------------------------------

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        if not self._host_ok():
            return self._send(403, b"forbidden host", "text/plain")
        url = urllib.parse.urlsplit(self.path)
        q = urllib.parse.parse_qs(url.query)
        path = url.path
        insp = self.server.inspector
        if path in ("/", "/index.html"):
            return self._index()
        if path.startswith("/static/"):
            return self._static(path[len("/static/"):])
        if path == "/api/status":
            return self._json(200, insp.status())
        if path == "/api/events":
            return self._events(q)
        if path == "/api/export":
            return self._export(q)
        self._send(404, b"not found", "text/plain")

    def do_POST(self):
        if not self._host_ok():
            return self._send(403, b"forbidden host", "text/plain")
        insp = self.server.inspector
        if urllib.parse.urlsplit(self.path).path != "/api/settings":
            return self._send(404, b"not found", "text/plain")
        tok = self.headers.get("X-Stele-Token", "")
        if not secrets.compare_digest(tok.encode(), insp.token.encode()):
            return self._json(403, {"error": "missing or wrong X-Stele-Token"})
        origin = self.headers.get("Origin")
        if not origin or origin != "http://" + self.headers.get("Host", ""):
            return self._json(403, {"error": "Origin must be this server"})
        try:
            n = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            n = -1
        if not 0 < n <= 4096:
            return self._json(400, {"error": "body of 1 to 4096 bytes required"})
        try:
            body = json.loads(self.rfile.read(n).decode("utf-8"))
        except ValueError:
            return self._json(400, {"error": "body is not valid JSON"})
        code, out = insp.apply_settings(body)
        self._json(code, out)

    def _index(self):
        insp = self.server.inspector
        with open(os.path.join(STATIC, "index.html"), "r", encoding="utf-8") as f:
            html = f.read()
        html = html.replace(TOKEN_PLACEHOLDER, insp.token).replace(
            LABEL_PLACEHOLDER, urllib.parse.quote(insp.label))
        self._send(200, html.encode("utf-8"), "text/html; charset=utf-8")

    def _static(self, rel):
        rel = urllib.parse.unquote(rel)
        full = os.path.realpath(os.path.join(STATIC, rel))
        if not full.startswith(os.path.realpath(STATIC) + os.sep) or not os.path.isfile(full):
            return self._send(404, b"not found", "text/plain")
        ctype = mimetypes.guess_type(full)[0] or "application/octet-stream"
        if ctype.startswith("text/") or ctype.endswith("javascript"):
            ctype += "; charset=utf-8"
        with open(full, "rb") as f:
            self._send(200, f.read(), ctype)

    def _events(self, q):
        store = self.server.inspector.store
        try:
            since = int(q.get("since", [self.headers.get("Last-Event-ID", "0")])[0] or 0)
        except ValueError:
            return self._json(400, {"error": "since must be an integer"})
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Accel-Buffering", "no")
        self.end_headers()
        try:
            self.wfile.write(b"retry: 4000\n\n")
            self.wfile.flush()
            while not self.server.stopping:
                recs = store.wait(since, KEEPALIVE_S)
                if not recs:
                    if self.server.stopping:
                        break
                    self.wfile.write(b": keep-alive\n\n")
                    self.wfile.flush()
                    continue
                chunk = "".join("id: %d\ndata: %s\n\n" % (ri, line) for ri, line, _ in recs)
                self.wfile.write(chunk.encode("utf-8"))
                self.wfile.flush()
                since = recs[-1][0]
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass

    def _export(self, q):
        insp = self.server.inspector

        def num(name):
            v = q.get(name, [None])[0]
            if v in (None, ""):
                return None
            return int(v)
        try:
            lo, hi = num("from"), num("to")
        except ValueError:
            return self._json(400, {"error": "from and to must be integers"})
        body = insp.store.export(lo, hi, insp.label, redact=q.get("redact", ["0"])[0] == "1")
        name = "stele-%s.stelerec" % time.strftime("%Y%m%d-%H%M%S", time.gmtime())
        self._send(200, body, "application/x-ndjson",
                   {"Content-Disposition": 'attachment; filename="%s"' % name})


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, addr, inspector, verbose=False):
        self.inspector = inspector
        self.verbose = verbose
        self.stopping = False
        try:
            self.loopback_only = ipaddress.ip_address(addr[0]).is_loopback
        except ValueError:
            self.loopback_only = addr[0] == "localhost"
        if ":" in addr[0]:
            self.address_family = socket.AF_INET6
        super().__init__(addr, Handler)
        inspector.http_addr = self.server_address[:2]

    def shutdown_all(self):
        self.stopping = True
        self.inspector.store.close()
        self.shutdown()


def make_server(args):
    """Builds store, listener and HTTP server from parsed arguments."""
    store = EventStore(args.buffer)
    insp = Inspector(store, args.label)
    if args.record:
        store.add_listener(RecordFile(args.record, args.label))
    http_host, http_port = parse_addr(args.http, "127.0.0.1")
    httpd = Server((http_host, http_port), insp, verbose=args.verbose)
    if args.replay:
        insp.replayer = FileReplayer(store, args.replay, args.speed, args.loop)
    else:
        insp.udp = UdpListener(store, [a for a in (args.allow or "").split(",") if a])
        udp_host, udp_port = parse_addr(args.udp)
        insp.udp.start(udp_host, udp_port)
    return httpd, insp


def build_parser():
    p = argparse.ArgumentParser(prog="stele-inspect", description=__doc__.split("\n")[0])
    p.add_argument("--udp", default="0.0.0.0:5599", help="UDP listen address (default %(default)s)")
    p.add_argument("--http", default="127.0.0.1:8088", help="web UI address (default %(default)s)")
    p.add_argument("--buffer", type=int, default=DEFAULT_CAPACITY,
                   help="ring buffer size in events (default %(default)s)")
    p.add_argument("--label", default="target", help="label shown in the connection pill")
    p.add_argument("--allow", help="accept datagrams only from these source IPs (comma separated)")
    p.add_argument("--record", metavar="FILE", help="also append every event to a .stelerec file")
    p.add_argument("--serial", help="not implemented in this build")
    p.add_argument("--baud", type=int, default=115200, help="not implemented in this build")
    p.add_argument("--replay", metavar="FILE",
                   help="play a .stelerec file as the event source instead of listening on UDP")
    p.add_argument("--speed", type=float, default=1.0,
                   help="replay speed, 1 is real time, 0 is as fast as possible (default 1)")
    p.add_argument("--loop", action="store_true", help="repeat the replayed file forever")
    p.add_argument("-v", "--verbose", action="store_true", help="log HTTP requests")
    return p


def main(argv=None):
    args = build_parser().parse_args(argv)
    if args.serial:
        print("stele-inspect: --serial is not implemented in this build", file=sys.stderr)
        return 2
    if not 100 <= args.buffer <= 1000000:
        print("stele-inspect: --buffer needs a number from 100 to 1000000", file=sys.stderr)
        return 2
    if args.speed < 0:
        print("stele-inspect: --speed must not be negative", file=sys.stderr)
        return 2
    try:
        httpd, insp = make_server(args)
    except RecordingError as e:
        print("stele-inspect: %s: %s" % (args.replay, e), file=sys.stderr)
        return 1
    except (OSError, ValueError) as e:
        print("stele-inspect: %s" % e, file=sys.stderr)
        return 1
    host, port = insp.http_addr
    if not httpd.loopback_only:
        print("stele-inspect: warning: %s is not a loopback address; anyone who can reach it "
              "can read the event stream" % host, file=sys.stderr)
    if insp.udp:
        print("stele-inspect: listening for events on udp://%s:%d" % insp.udp.address)
    else:
        print("stele-inspect: replaying %s (%d events, speed %g)" %
              (args.replay, len(insp.replayer.events), args.speed))
        insp.replayer.start()
    print("stele-inspect: UI at http://%s:%d/" % (host if ":" not in host else "[%s]" % host, port),
          flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.stopping = True
        insp.store.close()
        if insp.udp:
            insp.udp.stop()
        if insp.replayer:
            insp.replayer.stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
