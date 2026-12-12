# SPDX-License-Identifier: Apache-2.0
"""Schema of the Stele event stream (docs/INSPECTOR-UI.md section 3) and of
.stelerec files (section 7.1), written from the documents and DECISIONS.md
D-35 onwards, independent of the C serialiser. Standard library only."""
import json

DGRAM_MAX = 1200
VALUE_MAX = 256

INT, FLOAT, STR, NSTR, BOOL, ARR, OBJ = "int", "float", "str", "str|null", "bool", "array", "object"

KINDS = {
    "hello": {"ver": STR, "pid": INT, "mount": STR, "sync": STR, "dir": NSTR, "boot": INT, "limits": OBJ},
    "obj": {"p": STR, "ver": INT, "a": ARR, "q": STR, "np": BOOL},
    "w": {"p": STR, "cseq": INT, "a": ARR, "d": ARR, "ocb": INT, "pid": INT, "prio": INT, "np": BOOL},
    "cr": {"p": STR, "type": STR, "ocb": INT, "pid": INT},
    "rm": {"p": STR, "type": STR, "ocb": INT, "pid": INT},
    "tr": {"p": STR, "ocb": INT, "pid": INT},
    "open": {"ocb": INT, "pid": INT, "tid": INT, "prio": INT, "p": STR, "kind": STR, "mode": STR,
             "opts": ARR, "f": NSTR, "bl": INT, "grp": NSTR},
    "close": {"ocb": INT},
    "wt": {"ocb": INT, "prio": INT},
    "wk": {"p": STR, "ocbs": ARR, "n": INT},
    "sync": {"ocbs": ARR},
    "pg": {"ocb": INT, "p": STR, "dropped": INT},
    "lim": {"key": STR, "p": STR, "ocb": INT, "pid": INT, "err": STR},
    "j": {"rec": INT, "bytes": INT, "size": INT, "records": INT, "gen": INT, "dseq": INT},
    "cp": {"gen": INT, "snap": INT, "objects": INT, "dirs": INT, "ms": INT},
    "rc": {"boot": INT, "gen": INT, "replayed": INT, "torn": INT, "result": STR,
           "quarantine": NSTR, "clean": BOOL},
    "journal_error": {"errno": INT, "op": STR, "text": STR},
    "br": {"link": STR, "state": STR, "broker": NSTR, "client_id": NSTR, "root": NSTR,
           "published": INT, "acked": INT, "inflight": INT, "inbound": INT, "rejected": INT,
           "reconnects": INT, "purges": INT, "type_conflicts": INT, "stale": INT,
           "last_error": NSTR, "backoff_s": FLOAT},
    "map": {"p": STR, "attr": STR, "topic": STR, "retain": BOOL, "qos": INT, "qpp_type": NSTR},
}

ENUMS = {
    ("cr", "type"): {"obj", "dir"},
    ("rm", "type"): {"obj", "dir"},
    ("open", "kind"): {"obj", "all", "notify", "dir"},
    ("open", "mode"): {"full", "delta", "full+delta"},
    ("rc", "result"): {"ok", "truncated", "rescued"},
    ("journal_error", "op"): {"append", "truncate", "fsync", "compact"},
    ("br", "link"): {"mqtt", "qpp"},
    ("br", "state"): {"connecting", "connected", "backoff", "auth_failed", "pps_lost", "off",
                      "waiting", "reconnecting", "closed"},
}

SYNC_STATES = {"idle", "pending", "waiting", "purged"}


def _is(v, t):
    if t == INT:
        return isinstance(v, int) and not isinstance(v, bool) and v >= 0
    if t == FLOAT:
        return isinstance(v, (int, float)) and not isinstance(v, bool) and v >= 0
    if t == STR:
        return isinstance(v, str)
    if t == NSTR:
        return v is None or isinstance(v, str)
    if t == BOOL:
        return isinstance(v, bool)
    if t == ARR:
        return isinstance(v, list)
    if t == OBJ:
        return isinstance(v, dict)
    return False


def _no_dups(pairs):
    d = {}
    for k, v in pairs:
        if k in d:
            raise ValueError("duplicate key " + k)
        d[k] = v
    return d


def parse(text):
    return json.loads(text, object_pairs_hook=_no_dups)


def _check_attrs(ev, errs):
    a = ev["a"]
    for i, e in enumerate(a):
        if not (isinstance(e, list) and len(e) == 4 and all(isinstance(x, str) for x in e)):
            errs.append("a[%d] is not [name, enc, value, qual]" % i)
        elif e[3] not in ("", "n", "i", "-i", "n,i", "n,-i"):
            errs.append("a[%d] has an unknown qualifier %r" % (i, e[3]))
    for key in ("vt", "vl"):
        if key in ev:
            v = ev[key]
            if not (isinstance(v, list) and len(v) == len(a) and
                    all(isinstance(x, int) and not isinstance(x, bool) and x >= 0 for x in v)):
                errs.append(key + " must be a list of non-negative ints aligned with a")
    if "vt" in ev and "vl" in ev:
        errs.append("vt and vl together")
    if "vt" in ev:
        for e, t in zip(a, ev["vt"]):
            if t and len(e[2].encode("utf-8")) > VALUE_MAX:
                errs.append("a value longer than %d bytes is not cut" % VALUE_MAX)
            if t and t <= len(e[2].encode("utf-8")):
                errs.append("vt not larger than the cut value")
    for e in a:
        if isinstance(e, list) and len(e) == 4 and len(e[2].encode("utf-8")) > VALUE_MAX:
            errs.append("a value longer than %d bytes" % VALUE_MAX)
    if "d" in ev and not all(isinstance(x, str) for x in ev["d"]):
        errs.append("d must hold strings")


def check_event(text, recording=False):
    """Returns a list of problems (empty when the event is valid). With
    recording=True the envelope is the .stelerec one (dt instead of v and t)."""
    errs = []
    raw = text.encode("utf-8")
    if not recording and len(raw) > DGRAM_MAX:
        errs.append("datagram of %d bytes exceeds %d" % (len(raw), DGRAM_MAX))
    try:
        ev = parse(text)
    except ValueError as e:
        return ["not valid JSON: %s" % e]
    if not isinstance(ev, dict):
        return ["not an object"]
    if recording:
        if not _is(ev.get("dt"), FLOAT):
            errs.append("dt missing or not a non-negative number")
        if "v" in ev or "t" in ev:
            errs.append("recording lines carry dt, not v and t")
    else:
        if ev.get("v") != 1 or isinstance(ev.get("v"), bool):
            errs.append("v must be 1")
        if not _is(ev.get("src"), STR) or not ev.get("src"):
            errs.append("src missing")
        if not _is(ev.get("seq"), INT) or ev.get("seq", 0) < 1:
            errs.append("seq must be an integer >= 1")
        if not _is(ev.get("t"), FLOAT):
            errs.append("t must be a non-negative number")
        elif abs(ev["t"] * 1000 - round(ev["t"] * 1000)) > 1e-6 * max(1.0, ev["t"]):
            errs.append("t has more than millisecond precision")
    k = ev.get("k")
    if not isinstance(k, str):
        errs.append("k missing")
        return errs
    if k not in KINDS:
        errs.append("unknown kind " + k)
        return errs
    for name, t in KINDS[k].items():
        if name not in ev:
            errs.append("%s: missing field %s" % (k, name))
        elif not _is(ev[name], t):
            errs.append("%s: field %s is not %s" % (k, name, t))
        elif (k, name) in ENUMS and ev[name] not in ENUMS[(k, name)]:
            errs.append("%s: field %s has value %r" % (k, name, ev[name]))
    if errs:
        return errs
    if k in ("w", "obj"):
        _check_attrs(ev, errs)
    if k == "w":
        for key in ("part", "parts"):
            if key in ev and not _is(ev[key], INT):
                errs.append(key + " must be an int")
        if ("part" in ev) != ("parts" in ev):
            errs.append("part and parts go together")
        if "part" in ev and not (1 <= ev["part"] <= ev["parts"]):
            errs.append("part out of range")
    if k == "sync":
        for e in ev["ocbs"]:
            if not (isinstance(e, list) and len(e) == 3 and isinstance(e[0], int) and
                    e[1] in SYNC_STATES and isinstance(e[2], int)):
                errs.append("sync entry %r is not [ocb, state, bl]" % (e,))
    if k == "wk":
        if not all(isinstance(x, int) for x in ev["ocbs"]):
            errs.append("wk ocbs must be ints")
        if "part" not in ev and ev["n"] != len(ev["ocbs"]):
            errs.append("wk n does not match ocbs")
    if k == "open":
        if not all(isinstance(x, str) for x in ev["opts"]):
            errs.append("opts must hold strings")
    if k == "hello":
        for key, v in ev["limits"].items():
            if not _is(v, INT):
                errs.append("limits.%s is not an int" % key)
        if "mode" in ev and not isinstance(ev["mode"], str):
            errs.append("hello mode must be a string")
    if k in ("w", "cr", "rm", "tr", "obj", "pg", "wk") and not ev["p"].startswith("/"):
        errs.append("path is not absolute")
    return errs


def check_stream(lines):
    """Checks a whole event stream (one JSON object per entry): every event,
    and consecutive sequence numbers per source. Returns (problems, kinds)."""
    problems, kinds, last = [], set(), {}
    for i, text in enumerate(lines, 1):
        errs = check_event(text)
        for e in errs:
            problems.append("event %d: %s" % (i, e))
        if errs:
            continue
        ev = parse(text)
        kinds.add(ev["k"])
        prev = last.get(ev["src"])
        if prev is not None and ev["seq"] != prev + 1:
            problems.append("event %d: seq %d after %d (source %s)" % (i, ev["seq"], prev, ev["src"]))
        last[ev["src"]] = ev["seq"]
    return problems, kinds


def check_recording(lines):
    """Checks a .stelerec file: header, then events with dt. Returns problems."""
    problems = []
    if not lines:
        return ["empty file"]
    try:
        h = parse(lines[0])
    except ValueError as e:
        return ["line 1: not valid JSON: %s" % e]
    if not isinstance(h, dict) or h.get("stelerec") != 1:
        problems.append("line 1: header must have stelerec = 1")
    else:
        for key, t in (("label", STR), ("created", STR), ("source", STR), ("t0", FLOAT)):
            if not _is(h.get(key), t):
                problems.append("line 1: header field %s missing or wrong type" % key)
    last = -1.0
    for n, text in enumerate(lines[1:], 2):
        for e in check_event_rec(text):
            problems.append("line %d: %s" % (n, e))
        try:
            dt = parse(text).get("dt")
        except ValueError:
            continue
        if isinstance(dt, (int, float)):
            if dt < last:
                problems.append("line %d: dt goes backwards" % n)
            last = dt
    return problems


def check_event_rec(text):
    errs = check_event(text, recording=True)
    return errs
