#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# One-way mirror Stele PPS -> QPP, on a QNX 8.0 guest with a real QPP service.
# Run as root on the guest, after copying qpp (built from the QPP source), steled and stele-bridge:
#   QPP=/tmp/qpp STELED=/tmp/steled BRIDGE=/tmp/stele-bridge sh qpp-mirror-demo.sh
# It starts its own QPP (/dev/qpp-demo), steled (/pps-qpp-demo) and bridge, then stops them.
QPP=${QPP:-/tmp/qpp}; STELED=${STELED:-/tmp/steled}; BRIDGE=${BRIDGE:-/tmp/stele-bridge}
QM=/dev/qpp-demo; PM=/pps-qpp-demo; D=/tmp/qpp-demo.$$
mkdir -p "$D/pps"
cleanup() { [ -n "$BP" ] && kill "$BP" 2>/dev/null; [ -n "$SP" ] && kill "$SP" 2>/dev/null
            [ -n "$QP" ] && kill "$QP" 2>/dev/null; sleep 1; rm -rf "$D"; }
trap cleanup EXIT
say() { echo; echo "== $*"; }

say "start QPP $($QPP --version), steled and the bridge (MQTT off, QPP on)"
$QPP -m $QM -l ERR & QP=$!
$STELED -D -m $PM -p "$D/pps" >"$D/steled.log" 2>&1 & SP=$!
waitfor $QM 10; sleep 2
cat > "$D/bridge.conf" <<CFG
[bridge]
mount = $PM
label = qppdemo
[export]
path = $PM/demo/**
[mqtt]
enabled = no
[qpp]
enabled = yes
mount = $QM
root = $QM/stele
CFG
$BRIDGE -c "$D/bridge.conf" -D -v >"$D/bridge.log" 2>&1 & BP=$!
sleep 2

say "write two PPS objects through steled"
mkdir -p $PM/demo
printf 'temp_c:n:21.5\non:b:true\nname::kitchen\n' > $PM/demo/hvac
printf 'temp_c:n:19.25\n' > $PM/demo/lobby
sleep 3

say "QPP tree under $QM/stele/demo"
ls -R $QM/stele/demo
for f in hvac/temp_c hvac/on hvac/name lobby/temp_c; do
    echo "$f = $(cat "$QM/stele/demo/$f?text")   (datatype $(cat "$QM/stele/demo/$f?metadata=datatype"))"
done

say "change a value, then delete an object in PPS"
echo "temp_c:n:23.0" >> $PM/demo/hvac
rm $PM/demo/lobby
sleep 3
echo "hvac/temp_c = $(cat "$QM/stele/demo/hvac/temp_c?text")"
ls -R $QM/stele/demo

say "QPP service stopped and started again: the mirror writes the state again"
kill $QP; wait $QP 2>/dev/null; sleep 1
$QPP -m $QM -l ERR & QP=$!
i=0; while [ ! -e "$QM/stele/demo/hvac/temp_c" ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
echo "mirror back after about $i s"
ls -R $QM/stele/demo
echo "hvac/temp_c = $(cat "$QM/stele/demo/hvac/temp_c?text")"
