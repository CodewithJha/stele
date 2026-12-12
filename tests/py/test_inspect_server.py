#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Server logic of stele-inspect: T-INS-003 (ring buffer), T-INS-004 (SSE
reconnect), T-INS-005 (gap detection), T-INS-010 (export, python half) and
checks for the HTTP interface, the UDP listener and the file-replay source.
Standard library only; every server runs in-process on a loopback port."""
import http.client
import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools", "stele-inspect"))
import stele_schema as S  # noqa: E402
from tap import Tap  # noqa: E402
import server as srv  # noqa: E402
from store import EventStore, RecordingError, load_recording  # noqa: E402

SAMPLE = os.path.join(ROOT, "tests", "data", "hvac-session.stelerec")


def ev(seq, src="qemu1", k="w", **kw):
    e = {"v": 1, "src": src, "seq": seq, "t": 1796630400.0 + seq / 1000.0, "k": k}
    e.update(kw)
    return e


def start_http(store=None, label="qemu1"):
    store = store or EventStore()
    insp = srv.Inspector(store, label)
    httpd = srv.Server(("127.0.0.1", 0), insp)
    th = threading.Thread(target=httpd.serve_forever, daemon=True)
    th.start()
    return httpd, insp, httpd.server_address[1]


def stop_http(httpd):
    httpd.shutdown_all()
    httpd.server_close()


def read_sse(sock, want, timeout=5.0):
    """Reads SSE records from a connected socket until `want` ids were seen.
    Returns the list of (id, event dict)."""
    buf = b""
    got = []
    sock.settimeout(timeout)
    end = time.time() + timeout
    while len(got) < want and time.time() < end:
        try:
            chunk = sock.recv(65536)
        except socket.timeout:
            break
        if not chunk:
            break
        buf += chunk
        while b"\n\n" in buf:
            rec, buf = buf.split(b"\n\n", 1)
            rid, data = None, None
            for line in rec.decode().split("\n"):
                if line.startswith("id: "):
                    rid = int(line[4:])
                elif line.startswith("data: "):
                    data = json.loads(line[6:])
            if rid is not None and len(got) < want:
                got.append((rid, data))
    return got


def sse_open(port, since=None, header=None):
    s = socket.create_connection(("127.0.0.1", port), timeout=5)
    path = "/api/events" + ("?since=%d" % since if since is not None else "")
    extra = "Last-Event-ID: %s\r\n" % header if header is not None else ""
    s.sendall(("GET %s HTTP/1.0\r\nHost: 127.0.0.1:%d\r\n%s\r\n" % (path, port, extra)).encode())
    return s


def main():
    tap = Tap("inspect-server")

    # ---- T-INS-003: ring buffer ------------------------------------------
    st = EventStore()
    tap.ok(st.capacity == 50000, "T-INS-003 the default buffer holds 50 000 events")
    for i in range(1, 50501):
        st.add(ev(i))
    recs = st.since(0)
    ris = [r[0] for r in recs]
    tap.ok(len(recs) == 50000 and ris[0] == 501 and ris[-1] == 50500,
           "T-INS-003 the buffer keeps the newest 50 000 of 50 500 events",
           ["size %d first %d last %d" % (len(recs), ris[0], ris[-1])])
    tap.ok(ris == list(range(501, 50501)), "T-INS-003 indices are strictly increasing and gap free")
    tap.ok(recs[0][2]["seq"] == 501 and "rt" in recs[0][2] and recs[0][2]["ri"] == 501,
           "T-INS-003 each event carries ri and rt, and event 501 is the source's 501st")
    st.add(ev(50501))
    tap.ok(st.since(50500)[0][0] == 50501 and st.bounds() == (502, 50501),
           "T-INS-003 an index is never reused after old events fall out")
    st.set_capacity(100)
    tap.ok(len(st.since(0)) == 100 and st.bounds() == (50402, 50501),
           "T-INS-003 shrinking the buffer drops the oldest events")
    tap.ok(st.status()["buffer"] == {"size": 100, "capacity": 100, "first": 50402, "last": 50501},
           "T-INS-003 status reports the buffer fill")

    # ---- T-INS-005: gap detection ----------------------------------------
    g = EventStore()
    for s_ in (1, 2, 3, 7, 8):
        g.add(ev(s_))
    recs = [r[2] for r in g.since(0)]
    gaps = [e for e in recs if e["k"] == "gap"]
    tap.ok(len(gaps) == 1 and gaps[0]["from"] == 4 and gaps[0]["to"] == 6 and gaps[0]["src"] == "qemu1",
           "T-INS-005 a missing run of sequence numbers inserts one gap record",
           [json.dumps(gaps)])
    order = [e["seq"] if e["k"] != "gap" else "gap" for e in recs]
    tap.ok(order == [1, 2, 3, "gap", 7, 8], "T-INS-005 the gap record sits before the event after the hole",
           [str(order)])
    tap.ok(g.lost == {"qemu1": 3}, "T-INS-005 the lost counter is 3", [str(g.lost)])
    g.add(ev(12, src="qemu1/bridge"))
    g.add(ev(13, src="qemu1/bridge"))
    g.add(ev(9))
    tap.ok(g.lost == {"qemu1": 3, "qemu1/bridge": 0},
           "T-INS-005 sources are counted separately; a first event with seq > 1 is not a gap",
           [str(g.lost)])
    g.add(ev(1))                      # process restart
    g.add(ev(2))
    tap.ok(g.lost["qemu1"] == 3 and not [r for r in g.since(0) if r[2]["k"] == "gap" and r[2]["from"] != 4],
           "T-INS-005 seq 1 is a restart, not a gap")
    g.add(ev(2))
    g.add(ev(4))                      # 3 lost after the restart
    tap.ok(g.lost["qemu1"] == 4 and g.since(0)[-2][2]["from"] == 3 and g.since(0)[-2][2]["to"] == 3,
           "T-INS-005 a duplicate datagram does not move the counter back; the next hole is exact")
    g.add(ev(3))                      # late arrival
    tap.ok(g.lost["qemu1"] == 4, "T-INS-005 a late datagram adds no second gap")
    both = EventStore()
    both.add(ev(1, src="a"))
    both.add(ev(1, src="b"))
    both.add(ev(5, src="a"))
    both.add(ev(2, src="b"))
    tap.ok(both.lost == {"a": 3, "b": 0}, "T-INS-005 interleaved sources do not disturb each other")
    big = EventStore()
    big.add(ev(10441))
    big.add(ev(10754))
    gap = [r[2] for r in big.since(0) if r[2]["k"] == "gap"][0]
    tap.ok((gap["from"], gap["to"]) == (10442, 10753) and big.lost["qemu1"] == 312,
           "T-INS-005 the documented example: 312 events lost (seq 10442-10753)")
    bad = EventStore()
    bad.add_raw(b"not json at all \xff\xfe")
    bad.add_raw(b"[1,2,3]")
    bad.add_raw(json.dumps(ev(1)).encode())
    kinds = [r[2]["k"] for r in bad.since(0)]
    rawtxt = bad.since(0)[0][2]["raw"]
    tap.ok(kinds == ["bad", "bad", "w"] and bad.malformed == 2 and "not json" in rawtxt,
           "T-INS-005 a datagram that is not an event becomes a bad record and is counted")

    # ---- T-INS-004: SSE reconnect with since ------------------------------
    httpd, insp, port = start_http()
    store = insp.store
    for i in range(1, 41):
        store.add(ev(i))
    s1 = sse_open(port, since=0)
    first = read_sse(s1, 25)
    s1.close()                                        # drop mid-stream
    tap.ok([r[0] for r in first] == list(range(1, 26)), "T-INS-004 the first connection delivers events in order")
    for i in range(41, 81):                            # events arrive while disconnected
        store.add(ev(i))
    last = first[-1][0]
    s2 = sse_open(port, since=last)
    rest = read_sse(s2, 80 - last)
    got = [r[0] for r in first] + [r[0] for r in rest]
    tap.ok(got == list(range(1, 81)), "T-INS-004 reconnecting with since misses nothing and repeats nothing",
           ["got %d records" % len(got)])
    t0 = time.time()
    threading.Timer(0.2, lambda: store.add(ev(81))).start()
    live = read_sse(s2, 1)
    tap.ok(live and live[0][0] == 81 and live[0][1]["seq"] == 81,
           "T-INS-004 a connected client receives a live event")
    s2.close()
    s3 = sse_open(port, header="78")
    via_hdr = read_sse(s3, 3)
    tap.ok([r[0] for r in via_hdr] == [79, 80, 81], "T-INS-004 the Last-Event-ID header works like since")
    s3.close()

    # ---- HTTP interface ---------------------------------------------------
    c = http.client.HTTPConnection("127.0.0.1", port)
    c.request("GET", "/api/status")
    r = c.getresponse()
    status = json.loads(r.read())
    tap.ok(r.status == 200 and status["buffer"]["last"] == 81 and status["label"] == "qemu1" and
           status["lost_total"] == 0, "status reports buffer, label and lost count", [str(status)])
    c.close()
    c = http.client.HTTPConnection("127.0.0.1", port)
    c.request("GET", "/api/events?since=abc")
    r = c.getresponse()
    r.read()
    tap.ok(r.status == 400, "a bad since value is refused")
    c.close()

    def post(headers, body):
        cc = http.client.HTTPConnection("127.0.0.1", port)
        h = {"Content-Type": "application/json"}
        h.update(headers)
        cc.request("POST", "/api/settings", json.dumps(body), h)
        rr = cc.getresponse()
        out = (rr.status, json.loads(rr.read()))
        cc.close()
        return out
    host = "127.0.0.1:%d" % port
    origin = {"Origin": "http://" + host}
    tok = {"X-Stele-Token": insp.token}
    tap.ok(post(origin, {"label": "x"})[0] == 403, "settings: no token is refused")
    tap.ok(post(dict(tok, Origin="http://evil.example"), {"label": "x"})[0] == 403,
           "settings: a foreign Origin is refused")
    tap.ok(post(tok, {"label": "x"})[0] == 403, "settings: a missing Origin is refused")
    tap.ok(post(dict(origin, **{"X-Stele-Token": "wrong"}), {"label": "x"})[0] == 403,
           "settings: a wrong token is refused")
    code, out = post(dict(origin, **tok), {"label": "bench-1", "buffer": 5000})
    tap.ok(code == 200 and insp.label == "bench-1" and store.capacity == 5000,
           "settings: token and same-origin request change label and buffer size", [str(out)])
    tap.ok(post(dict(origin, **tok), {"buffer": 5})[0] == 400, "settings: an out-of-range buffer is refused")
    tap.ok(post(dict(origin, **tok), {"bogus": 1})[0] == 400, "settings: an unknown key is refused")
    c = http.client.HTTPConnection("127.0.0.1", port)
    c.request("GET", "/", headers={"Host": "evil.example"})
    r = c.getresponse()
    r.read()
    tap.ok(r.status == 403, "a foreign Host header is refused while bound to loopback (DNS rebinding)")
    c.close()
    c = http.client.HTTPConnection("127.0.0.1", port)
    c.request("GET", "/static/..%2f..%2fserver.py")
    r = c.getresponse()
    r.read()
    tap.ok(r.status == 404, "static files cannot escape the static directory")
    c.close()
    c = http.client.HTTPConnection("127.0.0.1", port)
    c.request("GET", "/static/fonts/InterVariable.woff2")
    r = c.getresponse()
    body = r.read()
    tap.ok(r.status == 200 and r.getheader("Content-Type") == "font/woff2" and body[:4] == b"wOF2",
           "fonts are served from the static directory as woff2")
    c.close()
    stop_http(httpd)

    # ---- UDP listener -----------------------------------------------------
    us = EventStore()
    lst = srv.UdpListener(us)
    lst.start("127.0.0.1", 0)
    uport = lst.address[1]
    cl = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    for i in (1, 2, 4):
        cl.sendto(json.dumps(ev(i)).encode(), ("127.0.0.1", uport))
    cl.sendto(b"garbage", ("127.0.0.1", uport))
    deadline = time.time() + 3
    while len(us.since(0)) < 5 and time.time() < deadline:
        time.sleep(0.02)
    ks = [r[2]["k"] for r in us.since(0)]
    tap.ok(ks == ["w", "w", "gap", "w", "bad"] and us.lost["qemu1"] == 1,
           "UDP datagrams become events, a lost one a gap, garbage a bad record", [str(ks)])
    blocker = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    blocker.bind(("127.0.0.1", 0))
    insp2 = srv.Inspector(us)
    insp2.udp = lst
    code, out = insp2.apply_settings({"udp": "127.0.0.1:%d" % blocker.getsockname()[1]})
    tap.ok(code == 409 and out["error"] == "Port %d is in use" % blocker.getsockname()[1] and
           lst.address[1] == uport, "an address that is in use is refused and the old listener stays",
           [str(out)])
    free = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    free.bind(("127.0.0.1", 0))
    fport = free.getsockname()[1]
    free.close()
    code, out = insp2.apply_settings({"udp": "127.0.0.1:%d" % fport})
    tap.ok(code == 200 and lst.address[1] == fport, "the UDP listener can move to another port")
    lst.stop()
    blocker.close()
    cl.close()
    al = EventStore()
    lst2 = srv.UdpListener(al, allow=["10.9.9.9"])
    lst2.start("127.0.0.1", 0)
    cl = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    cl.sendto(json.dumps(ev(1)).encode(), ("127.0.0.1", lst2.address[1]))
    time.sleep(0.4)
    tap.ok(al.since(0) == [], "--allow drops datagrams from other addresses")
    lst2.stop()
    cl.close()

    # ---- file replay source -----------------------------------------------
    header, evs = load_recording(SAMPLE)
    rs = EventStore()
    rp = srv.FileReplayer(rs, SAMPLE, speed=0)
    rp.start()
    rp.done.wait(5)
    got = [r[2] for r in rs.since(0)]
    with open(SAMPLE) as f:
        nlines = sum(1 for ln in f if ln.strip()) - 1
    tap.ok(len(got) == nlines and rp.done.is_set(), "replay: every line of the recording is played",
           ["%d of %d" % (len(got), nlines)])
    tap.ok([e["seq"] for e in got] == list(range(1, nlines + 1)) and rs.lost == {"sim1": 0},
           "replay: events get consecutive sequence numbers per source, so no gap appears")
    tap.ok(all(e["src"] == "sim1" and e["v"] == 1 and abs(e["t"] - (header["t0"] + d)) < 1e-6
               for e, (d, _) in zip(got, evs)), "replay: t is the header t0 plus dt")
    tap.ok(not any(S.check_event(json.dumps({k: v for k, v in e.items() if k not in ("ri", "rt")}))
                   for e in got), "replay: every replayed event is a valid stream event")
    paced = EventStore()
    t0 = time.time()
    quick = tempfile.NamedTemporaryFile("w", suffix=".stelerec", delete=False)
    quick.write('{"stelerec":1,"label":"q","created":"2026-12-09T10:00:00Z","source":"test","t0":1796810400.0}\n')
    quick.write('{"dt":0.0,"k":"tr","p":"/pps/a","ocb":0,"pid":1}\n{"dt":0.5,"k":"tr","p":"/pps/a","ocb":0,"pid":1}\n')
    quick.close()
    pr = srv.FileReplayer(paced, quick.name, speed=2.0)
    pr.start()
    pr.done.wait(5)
    el = time.time() - t0
    tap.ok(0.2 <= el < 0.45, "replay: the speed factor paces the events (0.5 s of data at 2x)", ["%.2f s" % el])
    lp = EventStore()
    pl = srv.FileReplayer(lp, quick.name, speed=0, loop=True)
    pl.start()
    deadline = time.time() + 3
    while len(lp.since(0)) < 7 and time.time() < deadline:
        time.sleep(0.01)
    pl.stop()
    lg = [r[2] for r in lp.since(0)]
    seqs = [e["seq"] for e in lg[:6]]
    ts = [e["t"] for e in lg[:6]]
    tap.ok(seqs == [1, 2, 3, 4, 5, 6] and lp.lost == {"q": 0} and ts == sorted(ts),
           "replay: a looped file continues sequence numbers and the clock", [str(seqs), str(ts)])
    os.unlink(quick.name)
    badf = tempfile.NamedTemporaryFile("w", suffix=".stelerec", delete=False)
    badf.write('{"stelerec":1,"label":"q","created":"x","source":"t","t0":1.0}\n{"dt":0,"k":"w"}\nnot json\n')
    badf.close()
    try:
        load_recording(badf.name)
        tap.ok(False, "replay: an invalid file is refused with its line number")
    except RecordingError as e:
        tap.ok(e.line == 3, "replay: an invalid file is refused with its line number", [str(e)])
    os.unlink(badf.name)

    # ---- T-INS-010 (python half): export ----------------------------------
    ex = EventStore()
    for e in [e for _, e in evs]:
        ex.add(dict(e))
    ex.add(dict(ev(900, src="sim1", k="tr", p="/pps/x", ocb=0, pid=1, t=1796810420.0)))   # leaves a gap
    text_out = ex.export(label="sim1").decode()
    lines = text_out.splitlines()
    problems = S.check_recording(lines)
    tap.ok(not problems and json.loads(lines[0])["source"] == "stele-inspect",
           "T-INS-010 an export is a valid .stelerec file", problems[:5])
    tap.ok(not any('"k":"gap"' in l or '"ri"' in l or '"rt"' in l for l in lines),
           "T-INS-010 an export holds no gap records and no server fields")
    sub = ex.export(3, 8, label="sim1").decode().splitlines()
    tap.ok(len(sub) == 7 and json.loads(sub[1])["dt"] == 0.0,
           "T-INS-010 an index range exports exactly those events and restarts dt at 0", [str(len(sub))])
    red = ex.export(label="sim1", redact=True).decode()
    wl = [json.loads(l) for l in red.splitlines()[1:] if '"k":"w"' in l][0]
    tap.ok(all(a[2] == "" for a in wl["a"]) and wl["vl"] == [len(a[2]) for a in [x for _, x in evs if x["k"] == "w"][0]["a"]],
           "T-INS-002 (inspector) redacted export removes values and keeps their lengths")
    tap.ok(not S.check_recording(red.splitlines()), "redacted export still matches the schema")
    replay_bin = os.environ.get("STELE_REPLAY_BIN")
    if replay_bin:
        tf = tempfile.NamedTemporaryFile("w", suffix=".stelerec", delete=False)
        tf.write(text_out)
        tf.close()
        r = subprocess.run([replay_bin, "-s", "0", "-n", tf.name], capture_output=True, text=True)
        tap.ok(r.returncode == 0 and "skipped 0" in r.stdout,
               "T-INS-010 stele-replay -n accepts an export of the inspector", [r.stdout, r.stderr])
        os.unlink(tf.name)
    else:
        tap.skip("T-INS-010 stele-replay -n accepts an export of the inspector", "STELE_REPLAY_BIN not set")

    # --record
    rec_path = tempfile.NamedTemporaryFile(suffix=".stelerec", delete=False).name
    os.unlink(rec_path)
    rst = EventStore()
    rst.add_listener(srv.RecordFile(rec_path, "x"))
    for e in [e for _, e in evs][:20]:
        rst.add(dict(e))
    with open(rec_path) as f:
        rl = f.read().splitlines()
    tap.ok(len(rl) == 21 and not S.check_recording(rl), "--record appends a valid .stelerec file")
    os.unlink(rec_path)

    # ---- the page and its files --------------------------------------------
    import re
    httpd, insp, port = start_http(label="my target")
    try:
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
        c.request("GET", "/")
        r = c.getresponse()
        page = r.read().decode()
        tap.ok(r.status == 200 and "__STELE_TOKEN__" not in page and insp.token in page and "my%20target" in page,
               "the index page carries the settings token and the label")
        refs = re.findall(r'(?:src|href)="(/static/[^"]+)"', page)
        refs += re.findall(r"from '(\./[^']+)'", open(os.path.join(ROOT, "tools", "stele-inspect", "static", "js", "app.js")).read())
        refs = [x if x.startswith("/static/") else "/static/js/" + x[2:] for x in refs]
        bad = []
        for ref in refs:
            c.request("GET", ref)
            rr = c.getresponse()
            rr.read()
            if rr.status != 200:
                bad.append("%s -> %d" % (ref, rr.status))
        tap.ok(len(refs) >= 12 and not bad, "every stylesheet, script and module the page loads is served", bad)
        css = open(os.path.join(ROOT, "tools", "stele-inspect", "static", "css", "tokens.css")).read()
        fonts = re.findall(r'url\("\.\./fonts/([^"]+)"\)', css)
        bad = []
        for f_ in fonts:
            c.request("GET", "/static/fonts/" + f_)
            rr = c.getresponse()
            body = rr.read()
            if rr.status != 200 or not body.startswith(b"wOF2"):
                bad.append(f_)
        tap.ok(len(fonts) == 4 and not bad, "the four self-hosted fonts are served as woff2", bad)
        c.close()
    finally:
        stop_http(httpd)
    return tap.finish()


if __name__ == "__main__":
    sys.exit(main())
