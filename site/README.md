# Stele site

Static GitHub Pages site. No build step.

- Build: `bash codelab/build.sh` (needs Go), then `sh site/build.sh` writes `_site/` (landing page, `try/` Inspector, `codelab/`). `.github/workflows/pages.yml` does the same and deploys on a push to master.
- Preview: `python3 -m http.server -d _site 8000`, then open http://127.0.0.1:8000/
- `try/` is the unchanged files of `tools/stele-inspect/static` plus `try-shim.js`, which answers `/api/status` and `/api/events` in the browser from `docs/evidence/site-replay/guest-session.stelerec`, a recording made on a QNX 8.0 guest. No server runs. The codelab export loads Material Icons and fonts from Google Fonts; its analytics element is removed by `site/build.sh`.
- Numbers: every figure in the results table is copied from `docs/evidence/`. `python3 site/check-numbers.py` checks each one against its evidence file.
- Fonts: Newsreader (subset), Albert Sans and DM Mono, all SIL OFL (see `fonts/`). Colours and type follow `docs/DESIGN.md` and the logo.
- The demo video loads from YouTube only after the play button is pressed.
