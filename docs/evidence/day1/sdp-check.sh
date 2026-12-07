#!/bin/bash
# Day 1 / G0 SDP checks of docs/BUILDING.md section 10, plus the qcc hello world.
# Usage: docs/evidence/day1/sdp-check.sh > docs/evidence/day1/sdp-check.log 2>&1
. "${QNX_SDP_ENV:-$HOME/qnx800/qnxsdp-env.sh}" >/dev/null
echo "# date: $(date -u '+%Y-%m-%d %H:%M:%S UTC')"
echo "# host: $(uname -srm)"
echo "# stele commit: $(git rev-parse --short HEAD)"
echo "# QNX_HOST=$QNX_HOST"
echo "# QNX_TARGET=$QNX_TARGET"
echo "\$ which qcc mkqnximage"; which qcc mkqnximage
echo "\$ qcc -V 2>&1 | head"; qcc -V 2>&1 | head
echo "\$ find \$QNX_TARGET -iname '*pps*' | sort"; find "$QNX_TARGET" -iname '*pps*' | sort
echo "\$ ls usr/sbin usr/bin (x86_64) | grep -i pps"
ls "$QNX_TARGET"/x86_64/usr/sbin "$QNX_TARGET"/x86_64/usr/bin 2>/dev/null | grep -i pps || echo "no pps binaries found"
echo "\$ find \$QNX_TARGET -path '*include*' -name 'pps.h'"; find "$QNX_TARGET" -path '*include*' -name 'pps.h'
echo "(end of find: empty output above means no pps.h)"
echo "\$ find \$QNX_TARGET -iname 'libpps*' -o -iname 'pps' -type f"
find "$QNX_TARGET" \( -iname 'libpps*' -o \( -iname 'pps' -type f \) \) | sort
echo "(empty output above means none)"
T=$(mktemp -d); cat > $T/hello.c <<'E'
#include <stdio.h>
int main(void){ puts("hello from qcc"); return 0; }
E
echo "\$ qcc -Vgcc_ntox86_64 hello.c -o hello"
qcc -Vgcc_ntox86_64 $T/hello.c -o $T/hello && file $T/hello; echo "exit=$?"
rm -rf $T
