# SPDX-License-Identifier: Apache-2.0
"""Event store of stele-inspect: ring buffer, server indices, gap detection,
export. Standard library only. No networking here, so it can be tested alone.
See docs/INSPECTOR-UI.md sections 4 and 7."""
import collections
import json
import threading
import time

DEFAULT_CAPACITY = 50000
BAD_RAW_MAX = 200


def _dumps(obj):
    return json.dumps(obj, separators=(",", ":"), ensure_ascii=False)


class EventStore:
    """Ring buffer of events. Every event gets a server index `ri` (starting
    at 1, never reused, strictly increasing) and a host receive time `rt`.
    Synthetic records are stored in the same sequence: `gap` (events lost
    between two sequence numbers of one source) and `bad` (a datagram that is
    not a valid event)."""

    def __init__(self, capacity=DEFAULT_CAPACITY, clock=time.time):
        self._cond = threading.Condition()
        self._buf = collections.deque()      # (ri, line, event)
        self._capacity = int(capacity)
        self._clock = clock
        self._next = 1
        self._last_seq = {}                  # src -> last accepted seq
        self.lost = {}                       # src -> lost events
        self.received = 0                    # valid events accepted
        self.malformed = 0
        self.last_rt = None
        self._listeners = []
        self._closed = False

    # ---- writing -----------------------------------------------------------

    def add_listener(self, fn):
        """fn(event) is called, under the store lock, for every real event
        (not for gap or bad records). Keep it short."""
        self._listeners.append(fn)

    def add(self, ev, rt=None):
        """Adds one event (a dict). Returns the list of stored records: a
        gap record first when events are missing, then the event."""
        if rt is None:
            rt = self._clock()
        out = []
        with self._cond:
            src, seq = ev.get("src"), ev.get("seq")
            if isinstance(src, str) and isinstance(seq, int) and not isinstance(seq, bool):
                last = self._last_seq.get(src)
                if last is not None and seq > last + 1 and seq != 1:
                    gap = {"v": 1, "src": src, "k": "gap", "from": last + 1, "to": seq - 1}
                    if isinstance(ev.get("t"), (int, float)):
                        gap["t"] = ev["t"]
                    self.lost[src] = self.lost.get(src, 0) + (seq - last - 1)
                    out.append(self._store(gap, rt))
                # seq 1 is a process restart; a lower number than the last is a
                # late or duplicated datagram and must not move the counter back
                if last is None or seq > last or seq == 1:
                    self._last_seq[src] = seq
                    self.lost.setdefault(src, 0)
            self.received += 1
            out.append(self._store(ev, rt))
            for fn in self._listeners:
                fn(ev)
            self._cond.notify_all()
        return out

    def add_raw(self, data, rt=None):
        """Adds one datagram or line of bytes. Anything that is not a JSON
        object with a string `k` is stored as a `bad` record."""
        if rt is None:
            rt = self._clock()
        try:
            ev = json.loads(data.decode("utf-8"))
        except (ValueError, UnicodeDecodeError):
            ev = None
        if not isinstance(ev, dict) or not isinstance(ev.get("k"), str):
            with self._cond:
                self.malformed += 1
                rec = self._store({"v": 1, "k": "bad", "len": len(data),
                                   "raw": data[:BAD_RAW_MAX].decode("utf-8", "replace")}, rt)
                self._cond.notify_all()
            return [rec]
        return self.add(ev, rt)

    def _store(self, ev, rt):
        ev["ri"] = self._next
        ev["rt"] = round(rt, 3)
        self._next += 1
        self.last_rt = rt
        rec = (ev["ri"], _dumps(ev), ev)
        self._buf.append(rec)
        while len(self._buf) > self._capacity:
            self._buf.popleft()
        return rec

    def set_capacity(self, n):
        with self._cond:
            self._capacity = int(n)
            while len(self._buf) > self._capacity:
                self._buf.popleft()

    def close(self):
        with self._cond:
            self._closed = True
            self._cond.notify_all()

    # ---- reading -----------------------------------------------------------

    @property
    def capacity(self):
        return self._capacity

    def bounds(self):
        """(first, last) server index in the buffer; (0, 0) when empty."""
        with self._cond:
            if not self._buf:
                return (0, 0)
            return (self._buf[0][0], self._buf[-1][0])

    def last_index(self):
        with self._cond:
            return self._next - 1

    def since(self, n):
        """Records with index above n, oldest first."""
        with self._cond:
            return self._since(n)

    def _since(self, n):
        out = []
        for rec in reversed(self._buf):
            if rec[0] <= n:
                break
            out.append(rec)
        out.reverse()
        return out

    def wait(self, n, timeout):
        """Blocks until a record above n exists, the store closes or the
        timeout (seconds) passes. Returns the new records (maybe none)."""
        with self._cond:
            if self._next - 1 <= n and not self._closed:
                self._cond.wait(timeout)
            return self._since(n)

    def range(self, lo=None, hi=None):
        with self._cond:
            return [r for r in self._buf
                    if (lo is None or r[0] >= lo) and (hi is None or r[0] <= hi)]

    def status(self):
        with self._cond:
            first = self._buf[0][0] if self._buf else 0
            last = self._buf[-1][0] if self._buf else 0
            now = self._clock()
            return {
                "received": self.received,
                "malformed": self.malformed,
                "last_event_age": None if self.last_rt is None else round(max(0.0, now - self.last_rt), 3),
                "lost": dict(self.lost),
                "lost_total": sum(self.lost.values()),
                "buffer": {"size": len(self._buf), "capacity": self._capacity,
                           "first": first, "last": last},
                "now": round(now, 3),
            }

    # ---- export ------------------------------------------------------------

    def export(self, lo=None, hi=None, label="target", redact=False):
        """The selected index range as .stelerec text (bytes). Gap and bad
        records are not events of the target and are left out."""
        events = [r[2] for r in self.range(lo, hi)
                  if r[2].get("k") not in ("gap", "bad") and isinstance(r[2].get("t"), (int, float))]
        return export_recording(events, label, redact)


def _redact(ev):
    ev = dict(ev)
    if ev.get("k") in ("w", "obj") and isinstance(ev.get("a"), list):
        a = []
        vl = []
        for e in ev["a"]:
            if isinstance(e, list) and len(e) == 4:
                n = len(str(e[2]).encode("utf-8"))
                vt = ev.get("vt")
                vl.append(vt[len(a)] if vt and vt[len(a)] else n)
                a.append([e[0], e[1], "", e[3]])
            else:
                a.append(e)
                vl.append(0)
        ev["a"] = a
        ev["vl"] = vl
        ev.pop("vt", None)
    if ev.get("k") == "open" and ev.get("f") is not None:
        ev["f"] = "redacted"
    return ev


def export_recording(events, label="target", redact=False):
    """Builds a .stelerec file (docs/INSPECTOR-UI.md 7.1) from events that
    carry the envelope (src, t)."""
    events = list(events)
    t0 = round(events[0]["t"], 3) if events else round(time.time(), 3)
    base = label
    for ev in events:
        if isinstance(ev.get("src"), str):
            base = ev["src"].split("/")[0]
            break
    created = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(t0))
    lines = [_dumps({"stelerec": 1, "label": base, "created": created,
                     "source": "stele-inspect", "t0": t0})]
    for ev in events:
        if redact:
            ev = _redact(ev)
        out = {"dt": max(0.0, round(ev["t"] - t0, 3)), "k": ev["k"]}
        if isinstance(ev.get("src"), str) and ev["src"] != base:
            out["src"] = ev["src"]
        for k, v in ev.items():
            if k not in ("v", "src", "seq", "t", "k", "ri", "rt"):
                out[k] = v
        lines.append(_dumps(out))
    return ("\n".join(lines) + "\n").encode("utf-8")


class RecordingError(ValueError):
    def __init__(self, line, msg):
        ValueError.__init__(self, "line %d: %s" % (line, msg))
        self.line = line


def load_recording(path):
    """Reads a .stelerec file. Returns (header, [(dt, event)]) where each event
    is a full stream event (v, src, seq, t, k, ...). Lines that already carry
    seq and src keep them; otherwise seq counts up per source from 1, a hello
    does not restart it (a replayed file is one process lifetime). Raises
    RecordingError with the line number."""
    with open(path, "r", encoding="utf-8") as f:
        raw = [ln.rstrip("\n") for ln in f]
    if not raw or not raw[0].strip():
        raise RecordingError(1, "empty file")
    try:
        header = json.loads(raw[0])
    except ValueError as e:
        raise RecordingError(1, "header is not valid JSON: %s" % e)
    if not isinstance(header, dict) or header.get("stelerec") != 1:
        raise RecordingError(1, "not a .stelerec file (header needs \"stelerec\":1)")
    t0 = header.get("t0")
    if not isinstance(t0, (int, float)) or isinstance(t0, bool):
        raise RecordingError(1, "header needs a numeric t0")
    label = header.get("label") if isinstance(header.get("label"), str) else "replay"
    seqs = {}
    out = []
    last_dt = 0.0
    for n, text in enumerate(raw[1:], 2):
        if not text.strip():
            continue
        try:
            ev = json.loads(text)
        except ValueError as e:
            raise RecordingError(n, "not valid JSON: %s" % e)
        dt = ev.get("dt") if isinstance(ev, dict) else None
        if not isinstance(ev, dict) or not isinstance(ev.get("k"), str) or \
                not isinstance(dt, (int, float)) or isinstance(dt, bool) or dt < 0:
            raise RecordingError(n, "needs an object with a string k and a non-negative dt")
        if dt < last_dt:
            raise RecordingError(n, "dt goes backwards")
        last_dt = dt
        del ev["dt"]
        src = ev.get("src") if isinstance(ev.get("src"), str) else label
        seqs[src] = ev["seq"] if isinstance(ev.get("seq"), int) else seqs.get(src, 0) + 1
        full = {"v": 1, "src": src, "seq": seqs[src], "t": round(t0 + dt, 3)}
        for k, v in ev.items():
            if k not in full:
                full[k] = v
        out.append((dt, full))
    return header, out
