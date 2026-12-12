#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Take the Board screenshot of an inspector that is fed by a real target.
Usage: /tmp/stele-ui-venv/bin/python tests/ui/screenshot_guest.py HTTP_URL OUT.png
Fails if the page shows the simulator banner or no live source."""
import sys
import time

sys.path.insert(0, __import__("os").path.dirname(__file__))
from ui_harness import find_browser  # noqa: E402
from playwright.sync_api import sync_playwright  # noqa: E402

url, out = sys.argv[1], sys.argv[2]
with sync_playwright() as p:
    b = p.chromium.launch(executable_path=find_browser(), args=["--no-sandbox"])
    page = b.new_page(viewport={"width": 1440, "height": 900})
    page.goto(url + "/#/board")
    page.wait_for_selector("text=/pps-ev", timeout=15000)
    time.sleep(2)
    if page.locator("[data-banner=sim]").count() != 0:
        sys.exit("simulator banner is showing")
    page.screenshot(path=out)
    b.close()
print("wrote", out)
