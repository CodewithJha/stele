#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Draw the README soak charts as SVG from the recorded CSV files.

Standard library only. Reads docs/evidence/soak/{guest,host}-soak.csv and
writes docs/assets/charts/*.svg. Every plotted point is a row of a CSV;
nothing is smoothed, fitted or extrapolated.

    python3 tools/readme-charts.py
"""
import csv
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EVID = os.path.join(ROOT, "docs", "evidence", "soak")
OUT = os.path.join(ROOT, "docs", "assets", "charts")

BG, PANEL = "#1d2125", "#262c32"
SAND, AMBER, TEAL, OFF, DIM = "#c9b38a", "#f2a93b", "#6fb7a8", "#ece7dc", "#8a8374"
MONO = "'DejaVu Sans Mono', Menlo, Consolas, monospace"
SERIF = "Georgia, 'Times New Roman', serif"
W, H = 900, 380
L, R, T, B = 78, 24, 64, 86


def load(name, sub="soak"):
    path = os.path.join(os.path.dirname(EVID), sub, name)
    if not os.path.exists(path):
        return None
    with open(path, newline="") as f:
        rows = [{k: int(v) for k, v in r.items()} for r in csv.DictReader(f)]
    return rows or None


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def nice_max(v):
    if v <= 0:
        return 1
    step = 10 ** (len(str(int(v))) - 1)
    for m in (1, 2, 3, 4, 5, 6, 8, 10):
        if v <= m * step:
            return m * step
    return 10 * step


def fmt(v):
    if v >= 1e6:
        return ("%.1f" % (v / 1e6)).rstrip("0").rstrip(".") + " M"
    if v >= 1e3:
        return ("%.1f" % (v / 1e3)).rstrip("0").rstrip(".") + " k"
    return "%g" % v


class Chart:
    def __init__(self, title, ylabel, ymax, source, note=None):
        self.title, self.ylabel, self.ymax = title, ylabel, ymax
        self.source, self.note = source, note
        self.body = []
        self.xmax = 3.0
        self.ticks = (0, 0.5, 1, 1.5, 2, 2.5, 3)

    def x(self, hours):
        return L + (W - L - R) * hours / self.xmax

    def y(self, v):
        return T + (H - T - B) * (1 - v / self.ymax)

    def add(self, s):
        self.body.append(s)

    def axes(self):
        a = []
        for i in range(6):
            v = self.ymax * i / 5
            y = self.y(v)
            a.append('<line x1="%d" x2="%d" y1="%.1f" y2="%.1f" stroke="#3a424a" stroke-width="1"/>' % (L, W - R, y, y))
            a.append('<text x="%d" y="%.1f" text-anchor="end" font-family="%s" font-size="11" fill="%s">%s</text>' % (L - 8, y + 4, MONO, SAND, fmt(v)))
        for h in self.ticks:
            x = self.x(h)
            a.append('<line x1="%.1f" x2="%.1f" y1="%d" y2="%d" stroke="#3a424a" stroke-width="1"/>' % (x, x, H - B, H - B + 4))
            a.append('<text x="%.1f" y="%d" text-anchor="middle" font-family="%s" font-size="11" fill="%s">%g</text>' % (x, H - B + 18, MONO, SAND, h))
        a.append('<text x="%d" y="%d" text-anchor="middle" font-family="%s" font-size="11" fill="%s">elapsed time (hours)</text>' % ((L + W - R) // 2, H - B + 36, MONO, SAND))
        a.append('<text transform="translate(16 %d) rotate(-90)" text-anchor="middle" font-family="%s" font-size="11" fill="%s">%s</text>' % ((T + H - B) // 2, MONO, SAND, esc(self.ylabel)))
        return "\n".join(a)

    def line(self, rows, col, color, label_xy=None, label=None):
        pts = " ".join("%.1f,%.1f" % (self.x(r["elapsed_s"] / 3600.0), self.y(r[col])) for r in rows)
        self.add('<polyline points="%s" fill="none" stroke="%s" stroke-width="1.8" stroke-linejoin="round"/>' % (pts, color))
        if label:
            self.add('<text x="%.1f" y="%.1f" font-family="%s" font-size="12" fill="%s">%s</text>' % (label_xy[0], label_xy[1], MONO, color, esc(label)))

    def svg(self):
        head = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" height="%d" role="img" aria-label="%s">'
                % (W, H, W, H, esc(self.title)))
        parts = [head, "<title>%s</title>" % esc(self.title),
                 '<rect width="%d" height="%d" rx="10" fill="%s"/>' % (W, H, BG),
                 '<rect x="%d" y="%d" width="%d" height="%d" fill="%s"/>' % (L, T, W - L - R, H - T - B, PANEL),
                 '<text x="24" y="34" font-family="%s" font-size="19" letter-spacing="1.5" fill="%s">%s</text>' % (SERIF, SAND, esc(self.title)),
                 self.axes()] + self.body
        parts.append('<text x="24" y="%d" font-family="%s" font-size="10.5" fill="%s">source: %s</text>' % (H - 24, MONO, DIM, esc(self.source)))
        if self.note:
            parts.append('<text x="24" y="%d" font-family="%s" font-size="10.5" fill="%s">%s</text>' % (H - 10, MONO, DIM, esc(self.note)))
        parts.append("</svg>\n")
        return "\n".join(parts)


def spread_after_hour(rows, col):
    """Same definition as tests/soak/mkresult.py: (max - min) / value at one hour."""
    late = [r[col] for r in rows if r["elapsed_s"] >= 3600]
    return (max(late) - min(late)) / late[0] if late else None


def chart_writes(g, h):
    top = nice_max(max(g[-1]["acked_writes"], h[-1]["acked_writes"]))
    c = Chart("Acknowledged writes, cumulative", "writes acknowledged", top,
              "docs/evidence/soak/guest-soak.csv, host-soak.csv (column acked_writes)",
              "The guest drives steled over /pps under QEMU software emulation, the host drives the core in-process: not a speed comparison.")
    c.line(g, "acked_writes", AMBER, (L + 12, T + 42), "QNX 8.0 guest: %s" % format(g[-1]["acked_writes"], ","))
    c.line(h, "acked_writes", TEAL, (L + 12, T + 24), "Linux host: %s" % format(h[-1]["acked_writes"], ","))
    return c


def chart_journal(rows, name, file_, color):
    top = nice_max(max(r["journal_bytes"] for r in rows))
    c = Chart("Journal size, %s" % name, "journal bytes", top, "docs/evidence/soak/%s (columns journal_bytes, compactions)" % file_,
              "Each dot is a sample in which the compaction counter had gone up; the journal then shrinks.")
    c.line(rows, "journal_bytes", color)
    prev = rows[0]["compactions"]
    n = 0
    for r in rows[1:]:
        if r["compactions"] > prev:
            n += r["compactions"] - prev
            c.add('<circle cx="%.1f" cy="%.1f" r="3.5" fill="%s" stroke="%s"/>' % (c.x(r["elapsed_s"] / 3600.0), c.y(r["journal_bytes"]), OFF, color))
        prev = r["compactions"]
    c.add('<text x="%d" y="%d" font-family="%s" font-size="12" fill="%s">compactions recorded: %d, max journal %s bytes</text>' % (L + 12, T + 22, MONO, OFF, rows[-1]["compactions"], format(max(r["journal_bytes"] for r in rows), ",")))
    return c


def chart_memory(rows, name, file_, color, what):
    top = nice_max(max(r["rss_kb"] for r in rows))
    sp = spread_after_hour(rows, "rss_kb")
    c = Chart("Memory over the run, %s" % name, "KiB (%s)" % what, top, "docs/evidence/soak/%s (column rss_kb)" % file_,
              "Spread after the first hour = (max - min) / value at 1 h. The recorded verdict is NOT a clean pass (SOAK-RESULT.md).")
    c.add('<rect x="%.1f" y="%d" width="%.1f" height="%d" fill="%s" opacity=".08"/>' % (c.x(1), T, c.x(3) - c.x(1), H - T - B, AMBER))
    c.line(rows, "rss_kb", color)
    late = [r["rss_kb"] for r in rows if r["elapsed_s"] >= 3600]
    c.add('<text x="%.1f" y="%d" font-family="%s" font-size="12" fill="%s">after 1 h: min %s, max %s KiB, spread %.2f %% (limit 5 %%)</text>' % (c.x(1) + 8, T + 20, MONO, AMBER, format(min(late), ","), format(max(late), ","), 100 * sp))
    return c


def chart_memory_threads(rows, name, file_, color):
    """The 1 hour guest run: memory and the thread count on the same time axis."""
    top = nice_max(max(r["rss_kb"] for r in rows))
    c = Chart("Memory and threads, %s, 1 hour run" % name, "KiB (MAP_PRIVATE, procfs)", top,
              "docs/evidence/soak-1h/%s (columns rss_kb, threads)" % file_,
              "Orange line: memory. Dots: samples with more threads than the usual count. Every dot sits on a memory peak.")
    c.xmax = 1.0
    c.ticks = (0, 0.25, 0.5, 0.75, 1)
    c.line(rows, "rss_kb", color)
    usual = max(set(r["threads"] for r in rows), key=lambda t: sum(1 for r in rows if r["threads"] == t))
    n = 0
    for r in rows:
        if r["threads"] > usual:
            n += 1
            c.add('<circle cx="%.1f" cy="%.1f" r="3" fill="%s" stroke="%s"/>' % (c.x(r["elapsed_s"] / 3600.0), c.y(r["rss_kb"]), OFF, color))
    c.add('<text x="%d" y="%d" font-family="%s" font-size="12" fill="%s">usual thread count %d; %d of %d samples above it; max %s KiB, min %s KiB</text>' % (L + 12, T + 22, MONO, OFF, usual, n, len(rows), format(max(r["rss_kb"] for r in rows), ","), format(min(r["rss_kb"] for r in rows), ",")))
    return c


def chart_clean(g, h):
    c = Chart("Events lost and errors, as recorded", "count (axis 0 to 1)", 1, "docs/evidence/soak/guest-soak.csv, host-soak.csv (events_lost, write_errors, read_errors)",
              "Events lost = gaps in the gauge sequence seen by the subscriber. Every sample of both runs is plotted.")
    for rows, color, name, dy in ((g, AMBER, "QNX 8.0 guest", 0), (h, TEAL, "Linux host", 18)):
        c.add('<polyline points="%s" fill="none" stroke="%s" stroke-width="2.4"/>' % (" ".join("%.1f,%.1f" % (c.x(r["elapsed_s"] / 3600.0), c.y(r["events_lost"] + r["write_errors"] + r["read_errors"])) for r in rows), color))
        mx = max(r["events_lost"] + r["write_errors"] + r["read_errors"] for r in rows)
        c.add('<text x="%d" y="%d" font-family="%s" font-size="12" fill="%s">%s: max of events_lost + write_errors + read_errors over %d samples = %d</text>' % (L + 12, T + 24 + dy, MONO, color, name, len(rows), mx))
    return c


PRIO = os.path.join(ROOT, "docs", "evidence", "priority")
PRIO_MODES = (("quiet", "no flood, 20/21", TEAL), ("prio", "flood 8, gauge 20/21", AMBER), ("control", "all at 8", OFF))


def chart_priority(sub, flooders):
    """Max gap between two gauge updates per run, from results.csv. Returns None without data."""
    path = os.path.join(PRIO, sub, "results.csv")
    if not os.path.exists(path):
        return None
    with open(path, newline="") as fh:
        rows = [r for r in csv.DictReader(fh) if r["sub_max_gap_us"]]
    if not rows:
        return None
    top_ms = max(int(r["sub_max_gap_us"]) for r in rows) / 1000.0
    c = Chart("Priority demo, %d flood writer%s: longest gap between gauge updates" % (flooders, "" if flooders == 1 else "s"), "max gap (ms)", nice_max(max(top_ms, 25)),
              "docs/evidence/priority/%s/results.csv (column sub_max_gap_us, one dot per run)" % sub,
              "QEMU software emulation: absolute times are not representative of hardware. Updates are due every 10 ms.")
    c.axes = lambda: _prio_axes(c)
    y20 = c.y(20)
    c.add('<line x1="%d" x2="%d" y1="%.1f" y2="%.1f" stroke="%s" stroke-dasharray="5 4"/>' % (L, W - R, y20, y20, DIM))
    c.add('<text x="%d" y="%.1f" text-anchor="end" font-family="%s" font-size="11" fill="%s">20 ms limit</text>' % (W - R - 6, y20 - 5, MONO, DIM))
    slot = (W - L - R) / float(len(PRIO_MODES))
    for i, (mode, label, color) in enumerate(PRIO_MODES):
        mine = [int(r["sub_max_gap_us"]) / 1000.0 for r in rows if r["mode"] == mode]
        cx = L + slot * (i + 0.5)
        for j, v in enumerate(mine):
            x = cx + (j - (len(mine) - 1) / 2.0) * 22
            c.add('<circle cx="%.1f" cy="%.1f" r="6" fill="%s" stroke="%s"/>' % (x, c.y(v), color, BG))
            c.add('<text x="%.1f" y="%.1f" text-anchor="middle" font-family="%s" font-size="10" fill="%s">%.1f</text>' % (x, c.y(v) - 10, MONO, color, v))
        c.add('<text x="%.1f" y="%d" text-anchor="middle" font-family="%s" font-size="12" fill="%s">%s</text>' % (cx, H - B + 20, MONO, color, esc(label)))
    return c


def _prio_axes(c):
    a = []
    for i in range(6):
        v = c.ymax * i / 5
        y = c.y(v)
        a.append('<line x1="%d" x2="%d" y1="%.1f" y2="%.1f" stroke="#3a424a" stroke-width="1"/>' % (L, W - R, y, y))
        a.append('<text x="%d" y="%.1f" text-anchor="end" font-family="%s" font-size="11" fill="%s">%s</text>' % (L - 8, y + 4, MONO, SAND, fmt(v)))
    a.append('<text transform="translate(16 %d) rotate(-90)" text-anchor="middle" font-family="%s" font-size="11" fill="%s">%s</text>' % ((T + H - B) // 2, MONO, SAND, esc(c.ylabel)))
    return "\n".join(a)


def main():
    os.makedirs(OUT, exist_ok=True)
    for sub, n in (("flood1", 1), ("flood2", 2)):
        pc = chart_priority(sub, n)
        if pc:
            name = "priority-max-gap-%s.svg" % sub
            with open(os.path.join(OUT, name), "w") as f:
                f.write(pc.svg())
            print("wrote", os.path.relpath(os.path.join(OUT, name), ROOT))
    g, h = load("guest-soak.csv"), load("host-soak.csv")
    if not g or not h:
        sys.exit("missing docs/evidence/soak/guest-soak.csv or host-soak.csv")
    charts = {
        "soak-acked-writes.svg": chart_writes(g, h),
        "soak-journal-guest.svg": chart_journal(g, "QNX 8.0 guest (steled)", "guest-soak.csv", AMBER),
        "soak-journal-host.svg": chart_journal(h, "Linux host (core in-process)", "host-soak.csv", TEAL),
        "soak-memory-guest.svg": chart_memory(g, "QNX 8.0 guest (steled)", "guest-soak.csv", AMBER, "MAP_PRIVATE, procfs"),
        "soak-memory-host.svg": chart_memory(h, "Linux host (core in-process)", "host-soak.csv", TEAL, "resident, whole soak process"),
        "soak-clean.svg": chart_clean(g, h),
    }
    g1 = load("guest-soak.csv", "soak-1h")
    if g1:
        charts["soak1h-memory-threads-guest.svg"] = chart_memory_threads(g1, "QNX 8.0 guest (steled)", "guest-soak.csv", AMBER)
    for name, c in charts.items():
        with open(os.path.join(OUT, name), "w") as f:
            f.write(c.svg())
        print("wrote", os.path.relpath(os.path.join(OUT, name), ROOT))


if __name__ == "__main__":
    main()
