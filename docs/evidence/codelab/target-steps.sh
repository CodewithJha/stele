#!/bin/bash
# Captures the target steps of codelab/stele-codelab.md and codelab/stele-pps-on-qnx8/stele-pps-on-qnx8.md.
# Run from the repository root with
#   - a stock mkqnximage guest on ssh port $STOCK_PORT (default 2223),
#   - a guest built by qnx/build-image.sh on ssh port $IMAGE_PORT (default 2222),
# both booted with qnx/run-qemu.sh, the SDP environment loaded, and QPP built from its own repository
# in $QPP_SRC (default ../qpp-src; QPP is not part of Stele). Writes docs/evidence/codelab/stepN-*.log.
# Steps 1 to 8 are the original steps, 9 is the QPP mirror on the guest, 10 runs stele-scan on the host.
# STEPS="9 10" runs only those; ONLY78=1 repeats steps 7 and 8 only.
KEY=${KEY:-$HOME/.ssh/stele_vm_key}
STOCK_PORT=${STOCK_PORT:-2223}
IMAGE_PORT=${IMAGE_PORT:-2222}
QPP_SRC=${QPP_SRC:-../qpp-src}
OUT=docs/evidence/codelab
SO="-i $KEY -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR"
stock() { ssh $SO -p $STOCK_PORT root@127.0.0.1 "$@" < /dev/null; }
image() { ssh $SO -p $IMAGE_PORT root@127.0.0.1 "$@" < /dev/null; }

head_() { # head_ "guest description"
    echo "# date: $(date '+%Y-%m-%d %H:%M:%S %Z') (host clock)"
    echo "# host: $(uname -srm), QEMU $(qemu-system-x86_64 --version | head -n 1 | sed 's/QEMU emulator version //')"
    echo "# target: QNX 8.0.0 x86_64 under QEMU, TCG (no KVM). Guest: $1"
    echo "# stele base commit: $(git rev-parse --short HEAD)"
}
# run G "cmd": print the command, run it on guest G (stock or image) and print the exit status
run() { printf '\n$ %s    # on the %s guest\n' "$2" "$1"; "$1" "$2" 2>&1; printf '[exit %s]\n' "$?"; }
hrun() { printf '\n$ %s\n' "$*"; sh -c "$*" 2>&1; printf '[exit %s]\n' "$?"; }
B=build/qnx-x86_64/bin
STOCK="stock mkqnximage image (build/vm), no Stele inside"
IMG="image from qnx/build-image.sh (build/image), no policy"

if [ -z "${ONLY78:-}" ] && [ -z "${STEPS:-}" ]; then
# Step 1
{ head_ "$STOCK"
  run stock "uname -a"
  run stock "ls /system/bin | wc -l"
} > $OUT/step1-boot.log

# Step 2: no /pps, and an unmodified app fails
scp $SO -P $STOCK_PORT $B/demo-hvac-hvac-ctl $B/demo-hvac-hvac-panel $B/demo-hvac-hvac-sim root@127.0.0.1:/tmp/ > /dev/null 2>&1
{ head_ "$STOCK"
  run stock "ls /pps"
  run stock "/tmp/demo-hvac-hvac-ctl 22 1 auto"
  run stock "/tmp/demo-hvac-hvac-panel 2"
} > $OUT/step2-fail.log

# Step 3: cross-build and copy
{ head_ "$STOCK"
  echo "# SDP: $(. ~/qnx800/qnxsdp-env.sh > /dev/null; qcc -Vgcc_ntox86_64 --version 2>&1 | head -n 1)"
  hrun ". ~/qnx800/qnxsdp-env.sh > /dev/null; rm -rf build/qnx-x86_64; make qnx 2>&1 | tail -n 6"
  hrun "ls -l $B/steled $B/stele-bridge $B/stele-replay $B/ppsprobe"
  hrun "scp -i $KEY -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -P $STOCK_PORT $B/steled $B/ppsprobe $B/stele-bridge root@127.0.0.1:/tmp/ && echo copied"
} > $OUT/step3-build.log
scp $SO -P $STOCK_PORT $B/steled $B/ppsprobe $B/stele-bridge qnx/stele-start.sh root@127.0.0.1:/tmp/ > /dev/null 2>&1

# Step 4: start steled non-root on the stock guest
{ head_ "$STOCK, steled copied to /tmp (docs/BUILDING.md 6.2)"
  run stock "mkdir -p /var/stele && chown 450:450 /var/stele && chmod 700 /var/stele && echo ready"
  run stock "(/tmp/steled -m /pps -p /var/stele -S group:50 -U 450:450 -n qemu1 -D -v > /tmp/steled.log 2>&1 &) ; sleep 2; ls -a /pps"
  run stock "pidin -p steled -F '%a %n uid=%U gid=%V euid=%W egid=%X'"
  run stock "head -n 4 /tmp/steled.log"
} > $OUT/step4-steled.log

# Step 5: the unmodified HVAC trio against steled
{ head_ "$STOCK, steled from step 4"
  run stock "(/tmp/demo-hvac-hvac-sim 9 > /tmp/sim.out 2>&1 &) ; (/tmp/demo-hvac-hvac-panel 9 > /tmp/panel.out 2>&1 &) ; sleep 1; /tmp/demo-hvac-hvac-ctl 18 2 cool; sleep 9; cat /tmp/panel.out"
  run stock "cat /pps/demo/hvac/status"
  run stock "cat /pps/demo/hvac/control"
  run stock "slay steled; sleep 1; echo stopped"
} > $OUT/step5-hvac.log

# Step 6: kill -9 and restart on the baked image (qnx/stele-start.sh starts steled at boot and restarts it)
{ head_ "$IMG"
  run image "mkdir /pps/demo && mkdir /pps/demo/hvac && echo ready"
  run image "/system/bin/demo-hvac-hvac-ctl 21 1 auto; echo 'setpoint_c:n:21.0' >> /pps/demo/hvac/control; cat /pps/demo/hvac/control"
  run image "pidin -p steled -F '%a %n uid=%U'"
  run image "slay -s KILL steled; sleep 4; pidin -p steled -F '%a %n uid=%U'"
  run image "cat /pps/demo/hvac/control"
} > $OUT/step6-crash.log

fi
if [ -z "${STEPS:-}" ]; then
# Steps 7 and 8: the bridge on the image guest against tests/support/minibroker.py on the host.
# The loader refuses an inbound path that is also exported (loop prevention), so step 7 exports only
# and step 8 allows inbound writes only.
CONF7='[bridge]\nmount = /pps\nlabel = qemu1\n\n[export]\npath = /pps/demo/hvac/**\n\n[mqtt]\nbroker = 10.0.2.2:18831\nqos = 1\n'
CONF8='[bridge]\nmount = /pps\nlabel = qemu1\n\n[mqtt]\nbroker = 10.0.2.2:18831\nqos = 1\n\n[inbound]\nallow = /pps/demo/hvac/control enc=n\n'
stopb() { image 'for p in $(pidin -p stele-bridge -F "%a" | tail -n +2); do slay -s TERM $p; done; sleep 1; true'; }
startb() { image "printf '$1' > /tmp/bridge.conf; ( sh -c 'exec /system/bin/stele-bridge -D -v -c /tmp/bridge.conf' > /tmp/bridge.log 2>&1 & ); sleep 1; true"; }
stopb
rm -f /tmp/codelab.fifo; mkfifo /tmp/codelab.fifo
python3 tests/support/minibroker.py -p 18831 < /tmp/codelab.fifo > /tmp/codelab-broker.out 2>&1 &
BPID=$!
exec 3> /tmp/codelab.fifo
sleep 1
image "printf 'temp_c:n:21.5\nsetpoint_c:n:21.0\nfan:n:1\nmode::auto\n' > /pps/demo/hvac/status; true"
startb "$CONF7"
sleep 6
image "printf 'temp_c:n:22.4\n' >> /pps/demo/hvac/status; sleep 1; true"
sleep 4
M7=$(grep -a "PUBLISH" /tmp/codelab-broker.out | grep -a "'dir': 'in'" | sed -e "s/'t': [0-9.]*, //" -e 's/{t=[0-9.]* /{/' | cut -c1-200)
L7=$(image 'tail -n 5 /tmp/bridge.log')
stopb
image "printf 'setpoint_c:n:21.0\n' >> /pps/demo/hvac/control; true"
B8=$(image "cat /pps/demo/hvac/control")
startb "$CONF8"
sleep 6
echo 'pub stele/qemu1/set/demo/hvac/control/setpoint_c 23.0' >&3
sleep 3
S8=$(image "cat /pps/demo/hvac/control; echo ---; tail -n 4 /tmp/bridge.log; true")
stopb
exec 3>&-
wait $BPID
rm -f /tmp/codelab.fifo
{ head_ "$IMG; broker: tests/support/minibroker.py on the host (no Mosquitto is installed here)"
  printf '\n$ python3 tests/support/minibroker.py -p 18831    # on the host; the guest reaches it at 10.0.2.2\n'
  echo '# bridge.conf on the guest:'; printf "$CONF7" | sed 's/^/#   /'
  printf '\n$ stele-bridge -D -v -c /tmp/bridge.conf    # on the guest\n'
  printf '$ printf "temp_c:n:22.4\\n" >> /pps/demo/hvac/status    # on the guest, 6 s later\n'
  echo '# PUBLISH packets the broker received from the bridge (host side; stand-in for mosquitto_sub -v):'
  echo "$M7"
  printf '\n# tail of the bridge log on the guest:\n%s\n' "$L7"
} > $OUT/step7-mqtt.log
{ head_ "$IMG; broker: tests/support/minibroker.py on the host"
  echo '# bridge.conf on the guest (second run):'; printf "$CONF8" | sed 's/^/#   /'
  printf '\n$ echo "pub stele/qemu1/set/demo/hvac/control/setpoint_c 23.0" | minibroker    # on the host, stand-in for mosquitto_pub\n'
  grep -a "inject" /tmp/codelab-broker.out
  printf '\n$ cat /pps/demo/hvac/control    # on the guest, before\n%s\n' "$B8"
  printf '\n$ cat /pps/demo/hvac/control; tail -n 4 /tmp/bridge.log    # on the guest, 3 s after\n'
  printf '%s\n' "$S8"
} > $OUT/step8-inbound.log
cp /tmp/codelab-broker.out $OUT/step7-broker-full.log
rm -f /tmp/codelab-broker.out
fi

# Step 9: the one-way PPS -> QPP mirror on the image guest, against a real QPP built from its own repository
if [ -z "${ONLY78:-}" ] && { [ -z "${STEPS:-}" ] || echo " $STEPS " | grep -q ' 9 '; }; then
make -C "$QPP_SRC" > /dev/null 2>&1
QPPBIN=$QPP_SRC/qpp/nto/x86_64/o/qpp
scp $SO -P $IMAGE_PORT $QPPBIN root@127.0.0.1:/tmp/qpp > /dev/null 2>&1
scp $SO -P $IMAGE_PORT $B/steled $B/stele-bridge demo/qpp-mirror-demo.sh tests/conformance/qpp.sh root@127.0.0.1:/tmp/ > /dev/null 2>&1
{ head_ "$IMG"
  echo "# QPP: commit $(git -C "$QPP_SRC" rev-parse HEAD), $(image '/tmp/qpp --version' | head -n 1), built from source with the SDP 8.0 toolchain (not part of this repository)"
  run image "QPP=/tmp/qpp STELED=/tmp/steled BRIDGE=/tmp/stele-bridge sh /tmp/qpp-mirror-demo.sh"
} > $OUT/step9-qpp.log
{ head_ "$IMG"
  echo "# QPP: commit $(git -C "$QPP_SRC" rev-parse HEAD), built from source with the SDP 8.0 toolchain (not part of this repository)"
  run image "QPP=/tmp/qpp BRIDGE=/tmp/stele-bridge STELED=/tmp/steled sh /tmp/qpp.sh"
} > $OUT/step9-qpp-tests.log
fi

# Step 10: stele-scan on the sample file of the "Audit your own code" step (host only, no QNX)
if [ -z "${ONLY78:-}" ] && { [ -z "${STEPS:-}" ] || echo " $STEPS " | grep -q ' 10 '; }; then
W=/tmp/stele-codelab-scan
rm -rf $W; mkdir -p $W
cat > $W/myapp.c <<'EOF'
#include <fcntl.h>
int main(void) {
    int fd = open("/pps/demo/hvac/status?wait,delta", O_RDONLY);
    int g = open("/pps/media/.all?deltadir,f=title", O_RDONLY);
    (void)fd; (void)g; return 0;
}
EOF
{ echo "# date: $(date '+%Y-%m-%d %H:%M:%S %Z') (host clock)"
  echo "# host: $(uname -srm), $(python3 --version)"
  echo "# This step runs on the Linux host only. stele-scan reads source text; it does not run on or against QNX."
  echo "# stele base commit: $(git rev-parse --short HEAD)"
  hrun "python3 tools/stele-scan/stele-scan.py $W --format markdown | sed -n '/^## Totals/,/^## Occurrences/p'"
  hrun "python3 tools/stele-scan/stele-scan.py $W --format json | python3 -c 'import json,sys; d=json.load(sys.stdin); print(json.dumps(d[\"summary\"], sort_keys=True))'"
} > $OUT/step10-scan.log
rm -rf $W
fi
