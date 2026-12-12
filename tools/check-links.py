#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check links in tracked Markdown files and in site/.

Relative links must point at an existing file or directory, and a #fragment must match a
heading (GitHub slug rules) or an id/name attribute in the target. External http(s) links are
only fetched with --external; they are reported, and a failure there is not an exit error
because remote hosts are flaky.

    python3 tools/check-links.py              # local links and anchors
    python3 tools/check-links.py --external   # also probe http(s) links with curl

Standard library only. Exit status 1 if a local link or anchor is broken.
"""
import concurrent.futures
import pathlib
import re
import subprocess
import sys
import urllib.parse

ROOT = pathlib.Path(__file__).resolve().parent.parent

FENCE = re.compile(r"^\s*(```|~~~)")
INLINE_CODE = re.compile(r"`[^`\n]*`")
MD_LINK = re.compile(r"!?\[(?:[^\]\\]|\\.)*\]\(\s*<?([^)\s>]+)>?(?:\s+\"[^\"]*\")?\s*\)")
REF_DEF = re.compile(r"^\s{0,3}\[[^\]]+\]:\s*<?(\S+?)>?(?:\s+.*)?$")
AUTOLINK = re.compile(r"<(https?://[^>\s]+)>")
HTML_ATTR = re.compile(r"""\b(?:href|src)\s*=\s*(?:"([^"]*)"|'([^']*)')""", re.I)
HTML_ID = re.compile(r"""\b(?:id|name)\s*=\s*(?:"([^"]*)"|'([^']*)')""", re.I)
HEADING = re.compile(r"^\s{0,3}(#{1,6})\s+(.*?)\s*#*\s*$")


def tracked_files():
    out = subprocess.run(["git", "-C", str(ROOT), "ls-files"], capture_output=True, text=True, check=True).stdout
    for name in out.splitlines():
        p = ROOT / name
        if not p.is_file():
            continue
        if name.endswith(".md") or (name.startswith("site/") and name.endswith((".html", ".js", ".css"))):
            yield p


def slug(text):
    text = re.sub(r"<[^>]+>", "", text)
    text = re.sub(r"!?\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = text.replace("`", "").replace("*", "")
    text = text.strip().lower()
    text = re.sub(r"[^\w\- ]", "", text, flags=re.UNICODE)
    return text.replace(" ", "-")


_anchor_cache = {}


def anchors(path):
    if path in _anchor_cache:
        return _anchor_cache[path]
    found = set()
    text = path.read_text(errors="replace")
    if path.suffix == ".md":
        seen = {}
        fenced = False
        for line in text.splitlines():
            if FENCE.match(line):
                fenced = not fenced
                continue
            if fenced:
                continue
            m = HEADING.match(line)
            if m:
                s = slug(m.group(2))
                n = seen.get(s, 0)
                seen[s] = n + 1
                found.add(s if n == 0 else f"{s}-{n}")
    for m in HTML_ID.finditer(text):
        found.add(m.group(1) or m.group(2))
    _anchor_cache[path] = found
    return found


def links(path):
    """Yield (line number, target) for each link in a file."""
    text = path.read_text(errors="replace")
    if path.suffix != ".md":
        if path.suffix == ".html":
            for i, line in enumerate(text.splitlines(), 1):
                for m in HTML_ATTR.finditer(line):
                    yield i, m.group(1) if m.group(1) is not None else m.group(2)
        return
    fenced = False
    for i, line in enumerate(text.splitlines(), 1):
        if FENCE.match(line):
            fenced = not fenced
            continue
        if fenced:
            continue
        line = INLINE_CODE.sub("", line)
        for m in MD_LINK.finditer(line):
            yield i, m.group(1)
        for m in AUTOLINK.finditer(line):
            yield i, m.group(1)
        m = None if line.lstrip().startswith("[^") else REF_DEF.match(line)
        if m:
            yield i, m.group(1)
        for m in HTML_ATTR.finditer(line):
            yield i, m.group(1) if m.group(1) is not None else m.group(2)


def check_local(path, line, target, errors):
    target = target.strip()
    if not target:
        return
    parsed = urllib.parse.urlsplit(target)
    if parsed.scheme in ("http", "https"):
        return
    if parsed.scheme or target.startswith("//"):
        return  # mailto:, data:, javascript: and the like
    rel = urllib.parse.unquote(parsed.path)
    frag = urllib.parse.unquote(parsed.fragment)
    if rel == "":
        dest = path
    elif rel.startswith("/"):
        # In site/ pages an absolute path is relative to the site root; on GitHub it is the repo root.
        base = ROOT / "site" if "site" in path.relative_to(ROOT).parts[:1] else ROOT
        dest = base / rel.lstrip("/")
    else:
        dest = path.parent / rel
    dest = pathlib.Path(*[p for p in dest.parts])
    try:
        dest = dest.resolve()
    except OSError:
        pass
    where = f"{path.relative_to(ROOT)}:{line}"
    if not dest.exists() and path.relative_to(ROOT).parts[0] == "site":
        # try/ and codelab/ only exist in the built site (site/build.sh writes _site/)
        built = (ROOT / "_site" / dest.relative_to(ROOT / "site")) if dest.is_relative_to(ROOT / "site") else None
        if built is not None and (built.exists() or rel.rstrip("/") in ("try", "codelab")):
            return
    if not dest.exists():
        errors.append(f"{where}: missing target {target}")
        return
    if frag and dest.is_file() and dest.suffix in (".md", ".html"):
        if frag.lower() not in {a.lower() for a in anchors(dest)} and not frag.startswith(":~:"):
            errors.append(f"{where}: no anchor #{frag} in {dest.relative_to(ROOT)}")


def probe(url):
    cmd = ["curl", "-sS", "-o", "/dev/null", "-L", "--max-time", "25", "--retry", "1", "-A", "stele-link-check",
           "-w", "%{http_code}", url]
    r = subprocess.run(cmd, capture_output=True, text=True)
    code = r.stdout.strip()
    if code in ("405", "403", "000"):
        r = subprocess.run(cmd[:1] + ["-r", "0-0"] + cmd[1:], capture_output=True, text=True)
        code = r.stdout.strip() or code
    return url, code, r.stderr.strip()


def main():
    external = "--external" in sys.argv
    errors = []
    urls = {}
    nfiles = nlinks = 0
    for path in tracked_files():
        nfiles += 1
        for line, target in links(path):
            nlinks += 1
            if re.match(r"https?://", target.strip()):
                urls.setdefault(target.strip(), f"{path.relative_to(ROOT)}:{line}")
            else:
                check_local(path, line, target, errors)
    print(f"checked {nlinks} links in {nfiles} files, {len(urls)} distinct external URLs")
    for e in errors:
        print("BROKEN", e)
    if external:
        bad = 0
        with concurrent.futures.ThreadPoolExecutor(8) as ex:
            for url, code, err in sorted(ex.map(probe, sorted(urls))):
                if not code.startswith(("2", "3")):
                    bad += 1
                    print(f"EXTERNAL {code} {url} (first seen {urls[url]}) {err}")
        print(f"external: {len(urls) - bad} of {len(urls)} returned 2xx or 3xx")
    print("local links:", "OK" if not errors else f"{len(errors)} broken")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
