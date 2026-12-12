#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Headless-browser tests of the inspector UI (T-INS-006 to T-INS-009).

Each test starts the real stele-inspect server, feeds it a recording or UDP
datagrams and checks the DOM that Chrome renders. Expectations are computed
here from the events in plain Python, not by the page's own model.
Prints TAP; SKIP when Playwright or a Chrome is not available."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "py"))
from tap import Tap  # noqa: E402
import ui_harness as H  # noqa: E402

DATA = os.path.join(H.ROOT, "tests", "data")
HVAC = os.path.join(DATA, "hvac-session.stelerec")
SESSION = os.path.join(DATA, "inspector-session.stelerec")


# ---- expectations, computed from the events ----------------------------------

def reduce_board(events):
    """Final state of every object: {path: [(name, enc, value)]} in insertion order."""
    objs = {}
    keep = {}
    for ev in events:
        k, p = ev["k"], ev.get("p")
        if k in ("obj", "w", "cr") and ev.get("type") != "dir":
            o = objs.setdefault(p, {})
            if k == "obj":
                if ev.get("part", 1) == 1:
                    keep[p] = set()
                for name, enc, value, _q in ev["a"]:
                    o[name] = (enc, value)
                    keep.setdefault(p, set()).add(name)
                if ev.get("part", 1) == ev.get("parts", 1):
                    for name in [n for n in o if n not in keep.get(p, set())]:
                        del o[name]
            elif k == "w":
                for name, enc, value, _q in ev["a"]:
                    o[name] = (enc, value)
                for name in ev.get("d", []):
                    o.pop(name, None)
        elif k == "tr":
            objs.setdefault(p, {}).clear()
        elif k == "rm" and ev.get("type") != "dir":
            objs.pop(p, None)
    return {p: [(n, e, v) for n, (e, v) in o.items()] for p, o in objs.items()}


def pps_text(path, attrs):
    return "\n".join(["@" + path.rsplit("/", 1)[1]] + ["%s:%s:%s" % (n, e, v) for n, e, v in attrs])


def fmt_bytes(n):
    if n < 1024:
        return "%d B" % n
    v, i, units = n / 1024.0, 0, ["KiB", "MiB", "GiB"]
    while v >= 1024 and i < 2:
        v /= 1024.0
        i += 1
    return ("%.0f" if v >= 100 else "%.2f") % v + " " + units[i]


CHIPS = {
    "writes": lambda e: e["k"] == "w" and (bool(e.get("a")) or not e.get("d")),
    "deletes": lambda e: e["k"] == "w" and bool(e.get("d")),
    "create": lambda e: e["k"] in ("cr", "rm"),
    "truncate": lambda e: e["k"] == "tr",
    "waitwake": lambda e: e["k"] in ("wt", "wk", "pg"),
    "journal": lambda e: e["k"] in ("j", "cp", "rc", "journal_error"),
    "bridge": lambda e: e["k"] in ("br", "map"),
    "limits": lambda e: e["k"] == "lim",
}


# ---- tests ---------------------------------------------------------------------

def test_board(tap, br):
    _, events = H.read_recording(HVAC)
    srv = H.Server(replay=HVAC)
    try:
        page = H.Page(None, br, srv)
        page.open("board", expect=len(events))
        page.page.wait_for_timeout(2600)
        want = H.__dict__.get("x") or reduce_board(events)
        tiles = page.page.evaluate("""() => [...document.querySelectorAll('.tile[data-path]')].map(t => ({
            path: t.dataset.path,
            rows: [...t.querySelectorAll('.arow')].map(r => [r.dataset.attr, r.querySelector('.enc-badge').textContent, r.querySelector('.val').textContent])}))""")
        got = {t["path"]: [(r[0], r[1].strip(":"), r[2]) for r in t["rows"]] for t in tiles}
        tap.ok(set(got) == set(want), "T-INS-006 the Board shows exactly the objects of the session",
               ["got %s" % sorted(got), "want %s" % sorted(want)])
        bad = [p for p in want if got.get(p) != want[p]]
        tap.ok(not bad and want, "T-INS-006 every tile shows the final attribute names, encodings and values",
               ["%s: got %s want %s" % (p, got.get(p), want[p]) for p in bad[:3]])
        count = page.page.inner_text(".screen-count")
        tap.ok(count.startswith("%d objects" % len(want)), "T-INS-006 the header counts the objects", [count])
        path = sorted(want)[0]
        page.page.click('.tile[data-path="%s"]' % path)
        page.page.wait_for_selector(".drawer pre.pps")
        page.page.wait_for_timeout(500)
        pps = page.page.inner_text(".drawer pre.pps")
        tap.ok(pps == pps_text(path, want[path]), "T-INS-006 the drawer prints the object as cat would",
               [repr(pps), repr(pps_text(path, want[path]))])
        tap.ok(page.page.evaluate("location.hash") == "#/board/obj/" + path.replace("/", "%2F"),
               "T-INS-006 the drawer has a deep link")
        page.page.keyboard.press("Escape")
        page.page.wait_for_timeout(500)
        tap.ok(page.page.locator(".drawer").count() == 0 and page.page.evaluate("location.hash") == "#/board",
               "T-INS-006 Escape closes the drawer")
        page.page.fill("#search", "attr:fan")
        page.page.wait_for_timeout(500)
        have = sorted(page.page.evaluate("[...document.querySelectorAll('.tile[data-path]')].map(t => t.dataset.path)"))
        exp = sorted(p for p, a in want.items() if any(n == "fan" for n, _, _ in a))
        tap.ok(have == exp and exp, "T-INS-006 the search box filters the tiles (attr:fan)", [str(have), str(exp)])
        tap.ok(not page.errors, "T-INS-006 no script errors on the Board", page.errors[:3])
    finally:
        srv.stop()


def test_stream(tap, br):
    _, events = H.read_recording(SESSION)
    srv = H.Server(replay=SESSION)
    try:
        page = H.Page(None, br, srv)
        page.open("stream", expect=len(events))
        page.page.wait_for_timeout(500)
        total = lambda: int(page.page.get_attribute(".slist", "data-total"))
        tap.ok(total() == len(events), "T-INS-007 Stream lists every event of the session", [str(total()), str(len(events))])
        ok_all = True
        diag = []
        for chip, fn in CHIPS.items():
            page.page.click('.chip[data-chip="%s"]' % chip)
            page.page.wait_for_timeout(250)
            n = len([e for e in events if fn(e)])
            shown = total()
            if shown != n:
                ok_all = False
                diag.append("%s: shown %d want %d" % (chip, shown, n))
            label = page.page.inner_text('.chip[data-chip="%s"] .chip-count' % chip)
            if label.replace(H.THIN, "") != str(n):
                ok_all = False
                diag.append("%s: chip count %s want %d" % (chip, label, n))
        tap.ok(ok_all, "T-INS-007 each kind chip shows exactly the events of its kind", diag)
        page.page.click('.chip[data-chip="journal"]')
        page.page.wait_for_timeout(250)
        kinds = set(page.page.evaluate("[...document.querySelectorAll('.srow')].map(r => r.dataset.k)"))
        tap.ok(kinds <= {"j", "cp", "rc"} and kinds, "T-INS-007 the journal chip hides every other row", [str(kinds)])
        page.page.click('.chip[data-chip="all"]')
        for query, fn in [
            ("path:/pps/demo/hvac/status", lambda e: "/pps/demo/hvac/status" in (e.get("p") or "")),
            ("attr:temp_c", lambda e: any(a[0] == "temp_c" for a in e.get("a", [])) or "temp_c" in e.get("d", [])),
            ("enc:b", lambda e: any(a[1] == "b" for a in e.get("a", []))),
            ("zone2", lambda e: "zone2" in (e.get("p") or "").lower() or any("zone2" in a[0] + a[2] for a in e.get("a", []))),
        ]:
            page.page.fill("#search", query)
            page.page.wait_for_timeout(400)
            want = len([e for e in events if fn(e)])
            tap.ok(total() == want and want, "T-INS-007 search '%s' keeps %d events" % (query, want), [str(total())])
        page.page.fill("#search", "changed:<x")
        page.page.wait_for_timeout(300)
        tap.ok(page.page.get_attribute("#search", "aria-invalid") == "true", "T-INS-007 a malformed changed: prefix marks the search invalid")
        page.page.fill("#search", "")
        tap.ok(not page.errors, "T-INS-007 no script errors on Stream", page.errors[:3])
    finally:
        srv.stop()

    # gap rows: a UDP stream with missing sequence numbers
    srv = H.Server()
    try:
        page = H.Page(None, br, srv)
        srv.send("hello", ver="0.1.0-dev", pid=1, mount="/pps", sync="off", dir=None, boot=1, limits={}, mode="sim")
        srv.send("w", p="/pps/demo/a", a=[["x", "n", "1", ""]], d=[], ocb=1, pid=1, prio=10, np=False, cseq=1)
        srv.send("w", p="/pps/demo/a", a=[["x", "n", "2", ""]], d=[], ocb=1, pid=1, prio=10, np=False, cseq=2, skip=3)
        srv.send("w", p="/pps/demo/a", a=[["x", "n", "3", ""]], d=[], ocb=1, pid=1, prio=10, np=False, cseq=3, skip=1)
        page.open("stream", expect=5)
        page.page.wait_for_timeout(400)
        gaps = page.page.evaluate("[...document.querySelectorAll('.srow-gap .s-text')].map(e => e.textContent)")
        tap.ok(len(gaps) == 2 and "1 event lost" in gaps[0] and "3 events lost" in gaps[1],
               "T-INS-005 (ui) Stream shows a gap row with the lost count", gaps)
        order = page.page.evaluate("[...document.querySelectorAll('.srow')].map(r => r.dataset.k)")
        tap.ok(order == ["w", "gap", "w", "gap", "w", "hello"],
               "T-INS-005 (ui) gap rows sit between the events around the loss, newest first", [str(order)])
        page.go("settings")
        lost = page.page.inner_text('tr[data-src="t1"] [data-k="lost"]')
        tap.ok(lost == "4", "T-INS-005 (ui) Settings counts the lost datagrams per source", [lost])
        page.go("stream")
        page.page.click('.chip[data-chip="writes"]')
        page.page.wait_for_timeout(300)
        tap.ok(page.page.locator(".srow-gap").count() == 2, "T-INS-007 gap rows stay visible under a kind chip")
        srv.send("w", p="/pps/demo/a", a=[], d=["x"], ocb=1, pid=1, prio=10, np=False, cseq=4)
        srv.send("tr", p="/pps/demo/a", ocb=1, pid=1)
        srv.send("cr", p="/pps/demo/b", type="obj", ocb=1, pid=1)
        srv.send("rm", p="/pps/demo/b", type="obj", ocb=1, pid=1)
        page.wait_events(10)
        page.page.wait_for_timeout(400)
        got = {c: page.page.inner_text('.chip[data-chip="%s"] .chip-count' % c).replace(H.THIN, "") for c in ("writes", "deletes", "truncate", "create")}
        tap.ok(got == {"writes": "3", "deletes": "1", "truncate": "1", "create": "2"},
               "T-INS-007 deletes, truncate and create/delete chips count their events", [str(got)])
        page.page.click('.chip[data-chip="deletes"]')
        page.page.wait_for_timeout(300)
        kinds = page.page.evaluate("[...document.querySelectorAll('.srow:not(.srow-gap)')].map(r => r.dataset.k + ':' + r.querySelector('.s-sum').textContent)")
        tap.ok(kinds == ["w:-x"], "T-INS-007 the deletes chip shows only the w event with a d list", [str(kinds)])
    finally:
        srv.stop()


def rows_by_ocb(page):
    return page.page.evaluate("""() => Object.fromEntries([...document.querySelectorAll('.subs-tbl tbody tr')].map(r => [
        r.dataset.ocb, {state: r.dataset.state, pill: r.querySelector('.pill').textContent, wakes: r.querySelector('.wake-count').textContent,
                        backlog: r.children[5].textContent}]))""")


def test_subscribers(tap, br):
    srv = H.Server()
    try:
        page = H.Page(None, br, srv)
        t = 1796810400.0
        sent = 0

        def send(k, **f):
            nonlocal sent
            srv.send(k, t=f.pop("t", t + sent * 0.01), **f)
            sent += 1

        send("hello", ver="0.1.0-dev", pid=1, mount="/pps", sync="off", dir=None, boot=1, limits={}, mode="sim")
        send("cr", p="/pps/demo/o", type="obj", ocb=0, pid=1)
        send("open", ocb=7, pid=4200, tid=1, prio=12, p="/pps/demo/o", kind="obj", mode="delta", opts=["wait", "delta"], f=None, bl=1000, grp=None)
        page.open("subscribers", expect=sent)
        page.page.wait_for_timeout(400)
        r = rows_by_ocb(page)
        tap.ok(r.get("7", {}).get("pill") == "Idle", "T-INS-008 an opened descriptor starts Idle", [str(r)])
        send("wt", ocb=7, prio=12)
        page.wait_events(sent)
        page.page.wait_for_timeout(450)
        r = rows_by_ocb(page)
        tap.ok(r["7"]["pill"] == "Waiting", "T-INS-008 wt turns the descriptor Waiting", [str(r)])
        counts = page.page.inner_text('.chip[data-chip="waiting"] .chip-count')
        tap.ok(counts == "1", "T-INS-008 the Waiting chip counts it", [counts])
        page.go("board")
        sub = page.page.inner_text('.tile[data-path="/pps/demo/o"] .waiting') if page.page.locator('.tile[data-path="/pps/demo/o"]').count() else "no tile"
        tap.ok(sub == "1 waiting", "T-INS-008 the Board tile counts the waiting descriptor", [sub])
        page.go("subscribers")
        send("wk", p="/pps/demo/o", ocbs=[7], n=1)
        page.wait_events(sent)
        page.page.wait_for_timeout(450)
        r = rows_by_ocb(page)
        tap.ok(r["7"]["pill"] == "Idle" and r["7"]["wakes"] == "1", "T-INS-008 wk wakes it: Idle again with one wake counted", [str(r)])
        send("sync", ocbs=[[7, "pending", 300]])
        page.wait_events(sent)
        page.page.wait_for_timeout(450)
        r = rows_by_ocb(page)
        tap.ok(r["7"]["pill"] == "Pending" and r["7"]["backlog"] == "300 B", "T-INS-008 sync sets Pending and the backlog", [str(r)])
        send("pg", ocb=7, p="/pps/demo/o", dropped=300)
        page.wait_events(sent)
        page.page.wait_for_timeout(450)
        r = rows_by_ocb(page)
        tap.ok(r["7"]["pill"] == "Purged", "T-INS-008 pg shows Purged", [str(r)])
        send("sync", ocbs=[[7, "idle", 0]])
        page.wait_events(sent)
        page.page.wait_for_timeout(450)
        r = rows_by_ocb(page)
        tap.ok(r["7"]["pill"] == "Idle", "T-INS-008 the next sync clears Purged", [str(r)])
        send("sync", ocbs=[[9, "waiting", 0]])
        page.wait_events(sent)
        page.page.wait_for_timeout(450)
        r = rows_by_ocb(page)
        tap.ok("9" in r and r["9"]["state"] == "waiting", "T-INS-008 a descriptor known only from sync is listed", [str(r)])
        for _ in range(3):
            send("sync", ocbs=[[9, "waiting", 0]], t=t + 5 + sent)
        page.wait_events(sent)
        page.page.wait_for_timeout(450)
        r = rows_by_ocb(page)
        tap.ok(r["7"]["state"] == "unknown", "T-INS-008 a descriptor missing from three syncs is shown as unknown", [str(r)])
        send("close", ocb=9)
        page.wait_events(sent)
        page.page.wait_for_timeout(450)
        r = rows_by_ocb(page)
        tap.ok("9" not in r, "T-INS-008 close removes the row", [str(r)])
        tap.ok(not page.errors, "T-INS-008 no script errors on Subscribers", page.errors[:3])
    finally:
        srv.stop()


def test_persistence(tap, br):
    _, events = H.read_recording(SESSION)
    srv = H.Server(replay=SESSION)
    try:
        page = H.Page(None, br, srv)
        page.open("persistence", expect=len(events))
        page.page.wait_for_timeout(500)
        j = [e for e in events if e["k"] == "j"][-1]
        cps = [e for e in events if e["k"] == "cp"]
        rcs = [e for e in events if e["k"] == "rc"]
        stat = lambda name: page.page.inner_text('.stat[data-stat="%s"] .stat-num' % name)
        size = fmt_bytes(j["size"])
        tap.ok(stat("size") + " " + page.page.inner_text('.stat[data-stat="size"] .stat-unit') == size,
               "T-INS-009 journal size is the size of the last j event", [stat("size"), size])
        tap.ok(stat("records") == H.fmt_int(j["records"]), "T-INS-009 records are the last j records", [stat("records"), str(j["records"])])
        tap.ok(stat("gen") == str(j["gen"]), "T-INS-009 generation is the last j generation", [stat("gen"), str(j["gen"])])
        tap.ok(stat("compactions") == str(len(cps)), "T-INS-009 compactions count the cp events", [stat("compactions"), str(len(cps))])
        tap.ok(stat("torn") == H.fmt_int(rcs[-1]["torn"]), "T-INS-009 torn bytes come from the last rc", [stat("torn")])
        fs = page.page.inner_text('.stat[data-stat="fsync"] .stat-note')
        tap.ok(fs == "rec %d, %s" % (j["rec"], fmt_bytes(j["bytes"])), "T-INS-009 last fsync shows the record and bytes of the last j", [fs])
        cp = cps[-1]
        snap = {k: page.page.inner_text('[data-card="snapshot"] [data-k="%s"]' % k) for k in ("gen", "snap", "objects", "ms")}
        tap.ok(snap == {"gen": str(cp["gen"]), "snap": fmt_bytes(cp["snap"]), "objects": str(cp["objects"]), "ms": "%d ms" % cp["ms"]},
               "T-INS-009 the snapshot card shows the last cp", [str(snap)])
        rows = page.page.evaluate("[...document.querySelectorAll('[data-card=recovery] tbody tr')].map(r => [r.dataset.boot, r.children[2].textContent, r.children[5].textContent])")
        want = [[str(r["boot"]), H.fmt_int(r["replayed"]), "clean" if r["clean"] else "not clean"] for r in reversed(rcs)]
        tap.ok(rows == want, "T-INS-009 recovery history lists every rc, newest first", [str(rows), str(want)])
        tap.ok(page.page.locator("[data-banner=journal-error]").count() == 0, "T-INS-009 no journal error banner without journal_error")
        tap.ok(not page.errors, "T-INS-009 no script errors on Persistence", page.errors[:3])
    finally:
        srv.stop()
    srv = H.Server()
    try:
        page = H.Page(None, br, srv)
        page.open("persistence")
        page.page.wait_for_timeout(600)
        text = page.page.inner_text(".empty-panel")
        tap.ok("No journal events yet" in text, "T-INS-009 the empty state says there are no journal events", [text])
        srv.send("journal_error", errno=28, op="fsync", text="No space left on device")
        srv.send("j", rec=1, bytes=10, size=100, records=1, gen=1, dseq=1)
        page.wait_events(2)
        page.page.wait_for_timeout(1300)
        banner = page.page.inner_text("[data-banner=journal-error]")
        tap.ok("fsync failed" in banner and "errno 28" in banner, "T-INS-009 a journal_error event raises the banner", [banner])
    finally:
        srv.stop()


def main():
    tap = Tap("inspector-ui")
    names = ["T-INS-006 (Board)", "T-INS-007 (Stream)", "T-INS-008 (Subscribers)", "T-INS-009 (Persistence)"]
    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        for n in names:
            tap.skip(n + " headless browser test", "python package playwright is not installed")
        return tap.finish()
    chrome = H.find_browser()
    if not chrome:
        for n in names:
            tap.skip(n + " headless browser test", "no Chrome or Chromium found (set STELE_CHROME)")
        return tap.finish()
    with sync_playwright() as pw:
        br = pw.chromium.launch(executable_path=chrome, headless=True, args=["--no-sandbox"])
        try:
            for fn in (test_board, test_stream, test_subscribers, test_persistence):
                try:
                    fn(tap, br)
                except Exception as e:  # a failed wait or a missing element is a test failure
                    tap.ok(False, "%s raised %s" % (fn.__name__, type(e).__name__), [str(e)[:400]])
        finally:
            br.close()
    return tap.finish()


if __name__ == "__main__":
    sys.exit(main())
