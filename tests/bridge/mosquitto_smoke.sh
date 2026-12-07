#!/bin/sh
# Smoke test of stele-bridge against a real Mosquitto broker. Usage:
#   mosquitto_smoke.sh <stele-bridge binary> <scratch dir>
# Needs mosquitto and mosquitto_sub on PATH. Starts a broker on a free-ish
# loopback port, runs the bridge over a plain-file "PPS" directory and checks
# that a retained state message arrives. Exit 0 on success.
bin=$1
dir=$2
port=$((20000 + $$ % 20000))
mkdir -p "$dir/mqtt/hvac"
: > "$dir/mqtt/hvac/.all?delta"
printf '@status\ntemp_c:n:22.0\n' > "$dir/mqtt/hvac/status"
cat > "$dir/mqtt/mosquitto.conf" <<EOF
listener $port 127.0.0.1
allow_anonymous true
EOF
cat > "$dir/mqtt/bridge.conf" <<EOF
[bridge]
mount = $dir/mqtt
label = smoke
[export]
path = $dir/mqtt/hvac/**
[mqtt]
broker = 127.0.0.1:$port
EOF
mosquitto -c "$dir/mqtt/mosquitto.conf" >/dev/null 2>&1 &
mpid=$!
sleep 1
"$bin" -D -c "$dir/mqtt/bridge.conf" &
bpid=$!
got=$(mosquitto_sub -h 127.0.0.1 -p "$port" -t 'stele/smoke/state/#' -C 1 -W 10 2>/dev/null)
kill "$bpid" 2>/dev/null
wait "$bpid" 2>/dev/null
kill "$mpid" 2>/dev/null
wait "$mpid" 2>/dev/null
[ "$got" = "22.0" ]
