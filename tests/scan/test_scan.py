#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Unit and command-line tests for the static PPS usage scanner."""
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "tests" / "py"))
from tap import Tap  # noqa: E402

SCANNER = ROOT / "tools" / "stele-scan" / "stele-scan.py"
spec = importlib.util.spec_from_file_location("stele_scan", SCANNER)
scan = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = scan
spec.loader.exec_module(scan)
FIXTURES = HERE / "fixtures"


def by_id(report):
    return {feature["id"]: feature for feature in report["features"]}


def main():
    tap = Tap("pps-scan")
    rows = scan.parse_matrix(ROOT / "docs" / "PPS-COMPAT.md")
    tap.ok(len(rows) == 62, "T-SCAN-001 all 62 compatibility rows parse")
    tap.ok(rows["C-22"]["status"] == "supported" and
           rows["C-38"]["status"] == "partial" and
           rows["C-41"]["status"] == "not supported" and
           rows["C-40"]["status"] == "unknown" and
           rows["C-60"]["status"] == "partial",
           "T-SCAN-002 matrix statuses map to the four report statuses")

    report = scan.scan(FIXTURES, ROOT / "docs" / "PPS-COMPAT.md")
    features = by_id(report)
    expected = {
        "pps-path", "wait", "delta", "deltadir", "nopersist", "notify",
        "opens", "filter", "verbose", "reflect", "crypt", "server", "flow",
        "hiwater", "cred", "unknown-option", "multiple-options", "encoding",
        "attribute-delete", "attr-nonpersist", "qualifier-clear", "item-set",
        "object-create-delete", "decoder-api", "encoder-api", "libpps",
        "all-delta", "all-full", "object-nonpersist", "pps-command",
        "change-notify", "critical", "backlog", "command-options",
        "read-format", "write-all",
    }
    tap.ok(expected <= set(features), "T-SCAN-003 requested path, option, syntax and API features are found",
           sorted(expected - set(features)))
    tap.ok(features["server"]["status"] == "not supported" and
           features["decoder-api"]["row"] == "C-60" and
           features["encoding"]["status"] == "partial" and
           features["unknown-option"]["status"] == "unknown",
           "T-SCAN-004 findings cite the correct matrix rows and statuses")
    tap.ok(not features["wait"]["occurrences"][0]["heuristic"] and
           all(o["heuristic"] for o in features["encoding"]["occurrences"]),
           "T-SCAN-005 direct paths are exact and bare syntax is heuristic")
    tap.ok(features["filter"]["occurrences"][0]["match"] == "?f=volume>=10+muted" and
           features["unknown-option"]["occurrences"][0]["match"] == "?flags=1",
           "T-SCAN-006 filter values and unknown flags retain their matched text")
    tap.ok("directories" not in features and "truncate" not in features,
           "T-SCAN-007 absent operations do not create findings")

    false_report = scan.scan(FIXTURES / "false_positives.cpp", ROOT / "docs" / "PPS-COMPAT.md")
    tap.ok(false_report["summary"]["occurrences"] == 0,
           "T-SCAN-008 comments, C++ scope operators, URLs and ternaries are ignored",
           false_report["features"])

    flags_report = scan.scan(FIXTURES / "shell_flags.sh", ROOT / "docs" / "PPS-COMPAT.md")
    tap.ok({f["id"] for f in flags_report["features"]} == {"pps-path"},
           "T-SCAN-008a shell flags are not attribute deletions", flags_report["features"])

    markdown = scan.render_markdown(report, "../../PPS-COMPAT.md")
    tap.ok("Static source scan only" in markdown and "patterns.cpp:10" in markdown and
           "[C-41](../../PPS-COMPAT.md)" in markdown and "; heuristic" in markdown,
           "T-SCAN-009 Markdown includes caveat, locations, rows and heuristic labels")
    encoded = json.dumps(report)
    decoded = json.loads(encoded)
    tap.ok(decoded["schema_version"] == 1 and
           decoded["summary"]["features_found"] == len(decoded["features"]),
           "T-SCAN-010 JSON is valid and internally consistent")

    with tempfile.TemporaryDirectory() as tmp:
        json_path = Path(tmp) / "report.json"
        md_path = Path(tmp) / "report.md"
        common = [sys.executable, str(SCANNER), str(FIXTURES), "--name", "fixture",
                  "--repo-url", "https://example.invalid/source", "--commit", "a" * 40,
                  "--license", "Test fixture license", "--matrix-link", "../../PPS-COMPAT.md"]
        jr = subprocess.run(common + ["--format", "json", "-o", str(json_path)],
                            capture_output=True, text=True)
        mr = subprocess.run(common + ["--format", "markdown", "-o", str(md_path)],
                            capture_output=True, text=True)
        cli_json = json.loads(json_path.read_text()) if jr.returncode == 0 else {}
        tap.ok(jr.returncode == 0 and mr.returncode == 0 and
               cli_json.get("commit") == "a" * 40 and
               md_path.read_text().startswith("# PPS usage scan: fixture"),
               "T-SCAN-011 CLI writes both formats and source metadata",
               [jr.stderr, mr.stderr])
    return tap.finish()


if __name__ == "__main__":
    sys.exit(main())
