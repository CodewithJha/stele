#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Build the QNX fork of claat if it is missing, then export the codelab to codelab/build-html/.
# Needs git and Go. Safe to run again. Override CLAAT_SRC to pick where qnx/tools is cloned.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
SRC=${CLAAT_SRC:-$HERE/../../tools-src}
PATH="$PATH:/usr/local/go/bin:${GOPATH:-$HOME/go}/bin"
export PATH

if ! command -v claat >/dev/null 2>&1; then
    command -v go >/dev/null 2>&1 || { echo "build.sh: Go is required to build claat" >&2; exit 1; }
    if [ ! -d "$SRC/claat" ]; then
        git clone --depth 1 https://github.com/qnx/tools.git "$SRC"
    fi
    (cd "$SRC/claat" && go install)
fi

claat export -f html -o "$HERE/build-html" "$HERE/stele-pps-on-qnx8/stele-pps-on-qnx8.md"
echo "built: $HERE/build-html/stele-pps-on-qnx8/index.html"
echo "preview: cd $HERE/build-html/stele-pps-on-qnx8 && claat serve"
