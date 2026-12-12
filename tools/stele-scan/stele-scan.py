#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Static PPS usage scanner. Python 3 standard library only."""

import argparse
import dataclasses
import json
import os
from pathlib import Path
import re
import sys
from collections import Counter

VERSION = 1
DEFAULT_COMPAT = Path(__file__).resolve().parents[2] / "docs" / "PPS-COMPAT.md"
SOURCE_SUFFIXES = {
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx",
    ".m", ".mm", ".qml", ".js", ".sh", ".bash", ".ksh", ".py",
    ".pro", ".pri", ".prf", ".cmake", ".service",
}
SOURCE_NAMES = {"CMakeLists.txt", "Makefile", "makefile"}
STATUS_MAP = {
    "supported": "supported",
    "partial": "partial",
    "not planned": "not supported",
    "stretch": "not supported",
    "unverified": "unknown",
}

FEATURES = {
    "pps-path": ("PPS object path under /pps", "C-01"),
    "directories": ("PPS directory creation or removal", "C-02"),
    "read-format": ("PPS @object read-format header", "C-05"),
    "encoding": ("PPS attribute encoding (::, :c:, :b:, :n:, :b64:, :json:)", "C-06"),
    "attribute-delete": ("Attribute deletion (-attr)", "C-08"),
    "truncate": ("Object truncation with O_TRUNC or ftruncate", "C-09"),
    "object-create-delete": ("Object creation or deletion", "C-11"),
    "nonblocking": ("Default non-blocking PPS access", "C-17"),
    "wait": ("Open option ?wait", "C-18"),
    "blocking-switch": ("Switch blocking mode with fcntl or FIONBIO", "C-19"),
    "delta": ("Open option ?delta", "C-22"),
    "deleted-in-delta": ("Deleted attributes in a delta stream", "C-24"),
    "reflect": ("Open option ?reflect", "C-25"),
    "backlog": ("Open option ?backlog or purge marker", "C-26"),
    "change-notify": ("PPS +@, -@ or #@ change notification", "C-27"),
    "ionotify": ("PPS ionotify subscription", "C-28"),
    "poll": ("PPS poll or select subscription", "C-29"),
    "all-full": ("Special object .all in full mode", "C-30"),
    "critical": ("Critical publisher or *@ notification", "C-31"),
    "all-delta": ("Special object .all in delta mode", "C-32"),
    "deltadir": ("Open option ?deltadir", "C-33"),
    "notify": ("Special object .notify or ?notify=id:value", "C-34"),
    "opens": ("Open option ?opens or %@ count notification", "C-35"),
    "filter": ("Open option ?f= filter", "C-36"),
    "nopersist": ("Open option ?nopersist", "C-37"),
    "verbose": ("Open option ?verbose", "C-38"),
    "multiple-options": ("Multiple comma-separated open options", "C-39"),
    "unknown-option": ("Unrecognised open option", "C-40"),
    "server": ("Server object, ?server, .server or @object.client-id", "C-41"),
    "flow": ("Open option ?flow or ^@ overflow marker", "C-42"),
    "hiwater": ("Open option ?hiwater", "C-43"),
    "cred": ("Open option ?cred", "C-44"),
    "crypt": ("Open option ?crypt", "C-45"),
    "attr-nonpersist": ("[n] attribute qualifier", "C-46"),
    "object-nonpersist": ("[n] object qualifier", "C-47"),
    "qualifier-clear": ("[-n] qualifier clear", "C-48"),
    "item-set": ("[i] or [-i] item-set qualifier", "C-50"),
    "command-options": ("pps service command-line options", "C-59"),
    "decoder-api": ("pps_decoder_* API", "C-60"),
    "encoder-api": ("pps_encoder_* API", "C-60"),
    "libpps": ("pps.h, libpps or -lpps dependency", "C-60"),
    "pps-command": ("PPS_CMD service command or ioctl", "C-60"),
    "write-all": ("Write to .all or an @ line in an object write", "C-62"),
}
OPTION_FEATURES = {
    "wait": "wait", "delta": "delta", "deltadir": "deltadir",
    "nopersist": "nopersist", "notify": "notify", "opens": "opens",
    "f": "filter", "verbose": "verbose", "reflect": "reflect",
    "backlog": "backlog", "server": "server", "flow": "flow",
    "hiwater": "hiwater", "cred": "cred", "crypt": "crypt",
    "critical": "critical",
}
PATH_RE = re.compile(r"(?<![A-Za-z0-9_])/pps(?=$|[/?\s\"'<>)|;,])")
QUERY_RE = re.compile(
    r"\?(?P<body>[A-Za-z][A-Za-z0-9_]*(?:=[^,\s\"'`;|)\]}]+)?"
    r"(?:,[A-Za-z][A-Za-z0-9_]*(?:=[^,\s\"'`;|)\]}]+)?)*)"
)
API_RES = {
    "decoder-api": re.compile(r"\bpps_decoder_[A-Za-z0-9_]+\b"),
    "encoder-api": re.compile(r"\bpps_encoder_[A-Za-z0-9_]+\b"),
    "libpps": re.compile(r"(?:\bpps\.h\b|\blibpps\b|(?<![A-Za-z0-9_])-lpps\b)"),
    "pps-command": re.compile(r"\bPPS_CMD(?:_[A-Za-z0-9_]+)?\b"),
}
ENCODING_RE = re.compile(
    r"\b[A-Za-z_][A-Za-z0-9_.]*(?P<token>:n:|:b:|:json:|:c:|:b64:)(?!:)"
)
STRING_ENCODING_RE = re.compile(
    r"(?:[\"']|\\n)\s*[A-Za-z_][A-Za-z0-9_.]*(?P<token>::)"
)
ATTR_DELETE_RES = (
    re.compile(r"(?P<quote>[\"'])\s*(?P<token>-[A-Za-z_][A-Za-z0-9_.]*)\\n\s*(?P=quote)"),
    re.compile(r"\becho\s+(?P<token>-(?!n\b|e\b|E\b)[A-Za-z_][A-Za-z0-9_.]*)\s*(?:$|[|;])", re.MULTILINE),
)
QUALIFIER_RE = re.compile(r"(?P<token>\[(?:-n|n|-i|i)\])(?P<object>@?)(?=[A-Za-z_])")
CHANGE_RE = re.compile(r"(?P<token>[+#-]@[A-Za-z_][A-Za-z0-9_.-]*)")


@dataclasses.dataclass(frozen=True)
class Occurrence:
    path: str
    line: int
    match: str
    heuristic: bool = False


@dataclasses.dataclass
class Finding:
    key: str
    occurrences: list


def parse_matrix(path):
    """Return row metadata; fail rather than inventing a compatibility status."""
    rows = {}
    with open(path, encoding="utf-8") as stream:
        for line in stream:
            cells = [cell.strip() for cell in re.split(r"(?<!\\)\|", line.strip())]
            if len(cells) < 7 or not re.fullmatch(r"C-\d+", cells[1]):
                continue
            row, feature, _public, status = cells[1:5]
            clean_status = status.replace("`", "").strip().lower()
            if clean_status not in STATUS_MAP:
                raise ValueError(f"{path}: {row}: unknown Stele status {status!r}")
            rows[row] = {
                "feature": feature.strip(),
                "matrix_status": status,
                "status": STATUS_MAP[clean_status],
            }
    missing = sorted({row for _name, row in FEATURES.values()} - set(rows))
    if missing:
        raise ValueError(f"{path}: scanner rows missing from matrix: {', '.join(missing)}")
    return rows


def mask_comments(text, shell):
    """Blank comments while preserving strings, byte positions and newlines."""
    chars = list(text)
    result = list(text)
    state = "code"
    quote = ""
    escaped = False
    i = 0
    while i < len(chars):
        ch = chars[i]
        nxt = chars[i + 1] if i + 1 < len(chars) else ""
        if state == "line-comment":
            if ch == "\n":
                state = "code"
            else:
                result[i] = " "
        elif state == "block-comment":
            if ch == "*" and nxt == "/":
                result[i] = result[i + 1] = " "
                i += 1
                state = "code"
            elif ch != "\n":
                result[i] = " "
        elif state == "string":
            if escaped:
                escaped = False
            elif ch == "\\" and quote != "'":
                escaped = True
            elif ch == quote:
                state = "code"
        elif shell:
            if ch in ("\"", "'"):
                state, quote = "string", ch
            elif ch == "#" and (i == 0 or chars[i - 1].isspace()):
                state = "line-comment"
                result[i] = " "
        else:
            if ch in ("\"", "'"):
                state, quote = "string", ch
            elif ch == "/" and nxt == "/":
                result[i] = result[i + 1] = " "
                i += 1
                state = "line-comment"
            elif ch == "/" and nxt == "*":
                result[i] = result[i + 1] = " "
                i += 1
                state = "block-comment"
        i += 1
    return "".join(result)


def source_files(root):
    root = Path(root)
    if root.is_file():
        if root.suffix in SOURCE_SUFFIXES or root.name in SOURCE_NAMES:
            yield root
        return
    for base, dirs, names in os.walk(root):
        dirs[:] = sorted(d for d in dirs if d not in {".git", ".hg", ".svn"})
        for name in sorted(names):
            path = Path(base) / name
            if path.suffix in SOURCE_SUFFIXES or name in SOURCE_NAMES:
                if path.is_file() and not path.is_symlink():
                    yield path


def line_number(text, offset):
    return text.count("\n", 0, offset) + 1


def scan_file(path, relative):
    raw = path.read_bytes()
    if b"\0" in raw:
        return {}, False
    text = raw.decode("utf-8", errors="replace")
    shell = (path.suffix in {".sh", ".bash", ".ksh", ".py", ".pro", ".pri", ".prf", ".cmake"}
             or path.name in {"Makefile", "makefile", "CMakeLists.txt"})
    clean = mask_comments(text, shell)
    direct_path = bool(PATH_RE.search(clean))
    api_file = any(regex.search(clean) for regex in API_RES.values())
    named_file = "qppsobject" in path.name.lower() or "qpps" in path.name.lower()
    anchored = direct_path or api_file or named_file
    found = {key: [] for key in FEATURES}

    def add(key, offset, token, heuristic=False):
        found[key].append(Occurrence(relative, line_number(clean, offset), token, heuristic))

    for match in PATH_RE.finditer(clean):
        add("pps-path", match.start(), "/pps")
    for key, regex in API_RES.items():
        for match in regex.finditer(clean):
            add(key, match.start(), match.group(0))

    # A query attached to a PPS path is exact. A stand-alone option string in a
    # PPS-related file is useful evidence, but remains explicitly heuristic.
    for match in QUERY_RE.finditer(clean):
        prefix = clean[max(0, match.start() - 160):match.start()]
        prefix = prefix.rsplit("\n", 1)[-1]
        attached = bool(PATH_RE.search(prefix)) or ".all" in prefix or ".notify" in prefix
        if not attached and not anchored:
            continue
        heuristic = not attached
        parts = match.group("body").split(",")
        for part in parts:
            name = part.split("=", 1)[0]
            key = OPTION_FEATURES.get(name, "unknown-option")
            add(key, match.start(), "?" + part, heuristic)
        if len(parts) > 1:
            add("multiple-options", match.start(), "?" + match.group("body"), heuristic)

    if anchored:
        heuristic = not direct_path
        for match in re.finditer(r"(?<![A-Za-z0-9_.])\.all(?=$|[?\s\"'/])", clean):
            line_start = clean.rfind("\n", 0, match.start())
            line_end = clean.find("\n", match.end())
            context = clean[line_start + 1:line_end if line_end >= 0 else len(clean)]
            previous_end = line_start
            previous_start = clean.rfind("\n", 0, previous_end)
            previous = clean[previous_start + 1:previous_end]
            logged = re.search(r"\b(?:perror|printf|fprintf|qCDebug|qCWarning|qDebug|qWarning)\b", context)
            continued_log = (context.lstrip().startswith("<<")
                             and re.search(r"\b(?:qCDebug|qCWarning|qDebug|qWarning)\b", previous))
            if logged or continued_log:
                continue
            key = "all-delta" if re.search(r"[?,]delta(?:\b|=)", context) else "all-full"
            add(key, match.start(), ".all", heuristic)
        for match in re.finditer(r"(?<![A-Za-z0-9_.])\.notify(?=$|[?\s\"'/])", clean):
            add("notify", match.start(), ".notify", heuristic)
        for match in re.finditer(r"(?<![A-Za-z0-9_.])\.server(?=$|[?\s\"'/])", clean):
            add("server", match.start(), ".server", heuristic)
        for match in ENCODING_RE.finditer(clean):
            add("encoding", match.start(), match.group("token"), True)
        for match in STRING_ENCODING_RE.finditer(clean):
            add("encoding", match.start(), match.group("token"), True)
        for regex in ATTR_DELETE_RES:
            for match in regex.finditer(clean):
                token = match.group("token")
                add("attribute-delete", match.start(), token, True)
                if re.search(r"[?,]delta\b", clean):
                    add("deleted-in-delta", match.start(), token, True)
        for match in QUALIFIER_RE.finditer(clean):
            token = match.group("token")
            if token in {"[n]", "[-n]"}:
                if token == "[-n]":
                    add("qualifier-clear", match.start(), token, True)
                add("object-nonpersist" if match.group("object") else "attr-nonpersist",
                    match.start(), token, True)
            else:
                add("item-set", match.start(), token, True)
        for match in CHANGE_RE.finditer(clean):
            add("change-notify", match.start(), match.group("token"), True)
        for regex, key, token in (
            (re.compile(r"\*@[A-Za-z_]"), "critical", "*@"),
            (re.compile(r"\^@[A-Za-z_]"), "flow", "^@"),
            (re.compile(r"%@[A-Za-z_]"), "opens", "%@"),
            (re.compile(r"\\\|@[A-Za-z_]"), "backlog", "|@"),
            (re.compile(r"@[A-Za-z_][A-Za-z0-9_]*\.[0-9]+"), "server", "@object.id"),
        ):
            for match in regex.finditer(clean):
                add(key, match.start(), token, True)
        for match in re.finditer(r"(?:^|\\n|[\"'])@[A-Za-z_][A-Za-z0-9_.-]*", clean, re.MULTILINE):
            if re.match(r"@[A-Za-z_][A-Za-z0-9_]*\.[0-9]+$", match.group(0).lstrip("\\n\"'")):
                continue
            add("read-format", match.start(), "@object", True)
            line_start = clean.rfind("\n", 0, match.start())
            line_end = clean.find("\n", match.end())
            context = clean[line_start + 1:line_end if line_end >= 0 else len(clean)]
            if re.search(r"\b(?:write|fprintf|printf|echo|fputs|puts)\b", context):
                add("write-all", match.start(), "@object in write", True)
        for match in re.finditer(r"(?:open|fopen)\s*\([^\n]*O_TRUNC|\bftruncate\s*\(", clean):
            add("truncate", match.start(), match.group(0).split("(", 1)[0] + "(...)", True)
        for match in re.finditer(r"(?:open|fopen)\s*\([^\n]*O_CREAT", clean):
            add("object-create-delete", match.start(), "O_CREAT", True)
        for match in re.finditer(r"(?:\bunlink\s*\([^\n]*/pps|\brm\s+(?:-[A-Za-z]+\s+)*/pps)", clean):
            add("object-create-delete", match.start(), "unlink/rm", False)
        for match in re.finditer(r"(?:\b(?:mkdir|rmdir)\s*\(?[^\n]*/pps)", clean):
            add("directories", match.start(), "mkdir/rmdir", False)
        for match in re.finditer(r"\b(?:O_NONBLOCK|FIONBIO)\b|\bfcntl\s*\(", clean):
            key = "blocking-switch" if match.group(0) != "O_NONBLOCK" else "nonblocking"
            add(key, match.start(), match.group(0), True)
        for match in re.finditer(r"\bionotify\s*\(", clean):
            add("ionotify", match.start(), "ionotify", True)
        for match in re.finditer(r"\b(?:poll|select)\s*\(", clean):
            add("poll", match.start(), match.group(0), True)
        for match in re.finditer(r"(?:^|\s)pps\s+(?:-[A-Za-z]+\s*)+", clean, re.MULTILINE):
            add("command-options", match.start(), "pps -...", True)
    return found, anchored


def scan(root, compat):
    root = Path(root).resolve()
    rows = parse_matrix(compat)
    findings = {key: Finding(key, []) for key in FEATURES}
    files = 0
    anchored_files = 0
    errors = []
    for path in source_files(root):
        try:
            found, anchored = scan_file(path, path.relative_to(root).as_posix())
        except OSError as exc:
            errors.append({"path": path.relative_to(root).as_posix(), "error": str(exc)})
            continue
        files += 1
        anchored_files += int(anchored)
        for key, occurrences in found.items():
            findings[key].occurrences.extend(occurrences)
    features = []
    for key, finding in findings.items():
        if not finding.occurrences:
            continue
        name, row = FEATURES[key]
        unique = sorted(set(finding.occurrences), key=lambda o: (o.path, o.line, o.match, o.heuristic))
        features.append({
            "id": key,
            "feature": name,
            "row": row,
            "matrix_feature": rows[row]["feature"],
            "matrix_status": rows[row]["matrix_status"],
            "status": rows[row]["status"],
            "occurrences": [dataclasses.asdict(o) for o in unique],
        })
    features.sort(key=lambda f: (int(f["row"][2:]), f["id"]))
    status_counts = Counter(f["status"] for f in features)
    return {
        "schema_version": VERSION,
        "root": str(root),
        "compatibility_matrix": str(Path(compat).resolve()),
        "files_scanned": files,
        "pps_related_files": anchored_files,
        "errors": errors,
        "summary": {
            "features_found": len(features),
            "occurrences": sum(len(f["occurrences"]) for f in features),
            "heuristic_occurrences": sum(o["heuristic"] for f in features for o in f["occurrences"]),
            "supported": status_counts["supported"],
            "partial": status_counts["partial"],
            "not_supported": status_counts["not supported"],
            "unknown": status_counts["unknown"],
        },
        "features": features,
    }


def add_metadata(report, args):
    if args.name:
        report["name"] = args.name
    for key in ("repo_url", "commit", "license"):
        value = getattr(args, key)
        if value:
            report[key] = value
    return report


def code(value):
    return "`" + str(value).replace("`", "'") + "`"


def render_markdown(report, matrix_link):
    title = report.get("name") or report["root"]
    summary = report["summary"]
    lines = [
        f"# PPS usage scan: {title}",
        "",
        "Static source scan only. It identifies PPS features in use; it does not show that an application builds or runs unchanged on Stele.",
        "",
    ]
    if report.get("repo_url"):
        lines.append(f"- Repository: <{report['repo_url']}>")
    if report.get("commit"):
        lines.append(f"- Commit: {code(report['commit'])}")
    if report.get("license"):
        lines.append(f"- License: {report['license']}")
    lines.extend([
        f"- Files scanned: {report['files_scanned']}; PPS-related files: {report['pps_related_files']}",
        f"- Status source: {code(matrix_link)}; heuristic matches are labelled below.",
        "- Reports contain file paths, line numbers and matched tokens only; no third-party source is included.",
        "",
        "## Totals",
        "",
        "| Features found | Occurrences | Heuristic occurrences | Supported | Partial | Not supported | Unknown |",
        "|---:|---:|---:|---:|---:|---:|---:|",
        f"| {summary['features_found']} | {summary['occurrences']} | {summary['heuristic_occurrences']} | {summary['supported']} | {summary['partial']} | {summary['not_supported']} | {summary['unknown']} |",
        "",
        "## Features",
        "",
        "| Scanner feature | Matrix row | Matrix status | Scanner status | Occurrences | Heuristic |",
        "|---|---|---|---|---:|---:|",
    ])
    for feature in report["features"]:
        count = len(feature["occurrences"])
        heuristic = sum(o["heuristic"] for o in feature["occurrences"])
        lines.append(
            f"| {feature['feature']} | [{feature['row']}]({matrix_link}) "
            f"({feature['matrix_feature']}) | {feature['matrix_status']} | {feature['status']} | {count} | {heuristic} |"
        )
    lines.extend(["", "## Occurrences", ""])
    if not report["features"]:
        lines.append("No recognised PPS usage found.")
    for feature in report["features"]:
        lines.append(f"### {feature['feature']} ({feature['row']})")
        lines.append("")
        lines.append(f"Stele status: **{feature['status']}** (matrix: {feature['matrix_status']}).")
        lines.append("")
        for occurrence in feature["occurrences"]:
            label = "; heuristic" if occurrence["heuristic"] else ""
            lines.append(
                f"- {code(occurrence['path'] + ':' + str(occurrence['line']))}: "
                f"{code(occurrence['match'])}{label}"
            )
        lines.append("")
    if report["errors"]:
        lines.extend(["## Read errors", ""])
        for error in report["errors"]:
            lines.append(f"- {code(error['path'])}: {error['error']}")
    return "\n".join(lines).rstrip() + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", help="source tree to scan")
    parser.add_argument("--compat", default=str(DEFAULT_COMPAT), help="PPS-COMPAT.md path")
    parser.add_argument("--format", choices=("markdown", "json"), default="markdown")
    parser.add_argument("-o", "--output", help="output file (default: stdout)")
    parser.add_argument("--name", help="codebase display name")
    parser.add_argument("--repo-url", help="canonical source repository URL")
    parser.add_argument("--commit", help="full source commit hash")
    parser.add_argument("--license", help="source license and license-file path")
    parser.add_argument("--matrix-link", default="docs/PPS-COMPAT.md", help="matrix link in Markdown")
    args = parser.parse_args(argv)
    try:
        report = add_metadata(scan(args.root, args.compat), args)
        if args.format == "json":
            output = json.dumps(report, indent=2, sort_keys=True) + "\n"
        else:
            output = render_markdown(report, args.matrix_link)
        if args.output:
            Path(args.output).write_text(output, encoding="utf-8")
        else:
            sys.stdout.write(output)
    except (OSError, ValueError) as exc:
        parser.exit(2, f"stele-scan: {exc}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
