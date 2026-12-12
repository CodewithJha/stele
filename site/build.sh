#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Assemble the GitHub Pages site into _site/ (or the directory given as $1).
#
#   site/                      the landing page, copied as it is
#   try/                       the Stele Inspector: the files of tools/stele-inspect/static, unchanged,
#                              plus site/try-shim.js, which answers /api/status and /api/events from
#                              docs/evidence/site-replay/guest-session.stelerec (no server)
#   codelab/                   the claat export of the codelab (run codelab/build.sh first)
#
# The codelab page needs the claat element scripts. They come from the QNX tools repository that
# codelab/build.sh clones: set CLAAT_SRC to its directory (default ../tools-src, as in build.sh).
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
OUT=${1:-$ROOT/_site}
case $OUT in /*) ;; *) OUT=$PWD/$OUT ;; esac
SRC=${CLAAT_SRC:-$ROOT/../tools-src}
UI=$ROOT/tools/stele-inspect/static
REC=$ROOT/docs/evidence/site-replay/guest-session.stelerec
CL=$ROOT/codelab/build-html/stele-pps-on-qnx8
EL=$SRC/site/app/elements/codelab-elements

[ -f "$CL/index.html" ] || { echo "site/build.sh: $CL/index.html is missing; run codelab/build.sh first" >&2; exit 1; }
[ -f "$EL/codelab-elements.js" ] || { echo "site/build.sh: $EL not found; set CLAAT_SRC to the qnx/tools checkout" >&2; exit 1; }
[ -f "$REC" ] || { echo "site/build.sh: $REC is missing" >&2; exit 1; }

rm -rf "$OUT"
mkdir -p "$OUT/try" "$OUT/codelab/js"

# landing page
(cd "$HERE" && cp -R index.html style.css main.js .nojekyll assets fonts "$OUT/")

# inspector
cp -R "$UI/css" "$UI/js" "$UI/fonts" "$OUT/try/"
cp "$HERE/try-shim.js" "$HERE/try-strip.css" "$OUT/try/"
cp "$REC" "$OUT/try/guest-session.stelerec"
sed -e 's#__STELE_TOKEN__##' \
    -e 's#__STELE_LABEL__#guest%20recording#' \
    -e 's#/static/#./#g' \
    -e 's#<link rel="icon" href="data:,">#<link rel="icon" href="../assets/favicon.svg" type="image/svg+xml">#' \
    -e 's#<title>stele inspector</title>#<title>Stele Inspector: recorded QNX 8.0 session</title>#' \
    -e 's#<link rel="stylesheet" href="./css/screens.css">#&\n<link rel="stylesheet" href="./try-strip.css">\n<script src="./try-shim.js"></script>#' \
    "$UI/index.html" > "$OUT/try/index.html"

# codelab: the page asks for ../js/*; analytics is left out
cp -R "$CL" "$OUT/codelab/"
for f in codelab-elements.js codelab-elements.css custom-elements.min.js native-shim.js prettify.js; do
    cp "$EL/$f" "$OUT/codelab/js/$f"
done
sed -i '/<google-codelab-analytics/d' "$OUT/codelab/stele-pps-on-qnx8/index.html"
cat > "$OUT/codelab/index.html" <<'E'
<!doctype html>
<meta charset="utf-8">
<title>Run a PPS app on QNX 8.0 with Stele</title>
<meta http-equiv="refresh" content="0; url=stele-pps-on-qnx8/">
<link rel="canonical" href="stele-pps-on-qnx8/">
<p><a href="stele-pps-on-qnx8/">Run a PPS app on QNX 8.0 with Stele</a></p>
E
echo "site/build.sh: wrote $OUT"
