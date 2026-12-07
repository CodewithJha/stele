# Move a 7.1 PPS HMI app to QNX 8.0 with Stele, then to QPP or MQTT

**Draft, partly run.** Steps marked **HOST** were run on a Linux host and their output below is real (raw log: [docs/evidence/codelab/host-steps.log](../docs/evidence/codelab/host-steps.log)). Steps marked **TARGET STEPS (pending, not yet run)** need QNX SDP 8.0 and a QEMU guest. They have not been run. They show the intended commands and name the file where the real output will go. No output is invented. See [README.md](README.md) for the checklist.

| | |
|---|---|
| Duration | about 60 minutes when finished (the HOST steps take about 10 minutes) |
| Level | intermediate: a Linux shell and reading C |
| Host | x86-64 Linux, Ubuntu 22.04 or 24.04 |
| Cost | free |

## Step 0: Overview

PPS (Persistent Publish/Subscribe) kept system state as small text objects under `/pps`. Programs used plain `open()`, `read()` and `write()`. QNX SDP 8.0 lists PPS as discontinued: "PPS and PiPS: Discontinued, alternative: MQTT, RabbitMQ and FastDDS" ([notice](https://qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/general.html)).

Stele is an independent, clean-room project. It implements a documented subset of PPS behaviour. It is not PPS and does not claim to be identical to it. See [docs/PPS-COMPAT.md](../docs/PPS-COMPAT.md).

There are three migration stages:

1. Run the old app unchanged on 8.0 (Stele's `steled`).
2. Bridge the same state to MQTT (Stele's `stele-bridge`).
3. Rewrite the app for MQTT or QPP.

What is built today: the portable core, the bridge, the replay tool, the simulator and the inspector, all on a Linux host. What is not built: `steled` (the QNX resource manager) and the demo apps. The HOST steps below use the simulator in place of `steled`. A simulator is not QNX and proves nothing about QNX.

## Step 1: Boot a QNX 8.0 QEMU target

### TARGET STEPS (pending, not yet run)

1. Load the SDP environment and build an image (see [docs/BUILDING.md](../docs/BUILDING.md) §2 and §6):

```sh
source ~/qnx800/qnxsdp-env.sh
mkdir -p ~/stele-vm && cd ~/stele-vm
mkqnximage --type=qemu --arch=x86_64 --build
mkqnximage --run
```

2. Log in to the guest over SSH and run `uname -a`.

Expected: a QNX 8.0 kernel line. Real output goes to `docs/evidence/codelab/step1-boot.log`. The exact `mkqnximage` options are to be verified against SDP 8.0.

## Step 2: Meet the 7.1 app and watch it fail

### TARGET STEPS (pending, not yet run)

1. In the guest, run `ls /pps`.

Expected: an error, because 8.0 has no PPS service. Real output goes to `docs/evidence/codelab/step2-fail.log`. That an 8.0 image has no `/pps` is itself to be verified against SDP 8.0.

The HVAC demo apps (`hvac-ctl`, `hvac-sim`, `hvac-panel`) are planned and do not exist yet, so the failing app run cannot be written yet.

## Step 3: Build Stele

### HOST

1. Clone the repository and enter it. (The checks in this draft were run from a local clone.)

```sh
git clone https://github.com/CodewithJha/stele.git
cd stele
```

2. Build and run the host tests. This needs no QNX software.

```sh
make host sim test
```

Expected last line (from a fresh run on 2026-12-07; the count changes as tests are added):

```text
TOTAL tests run 182  passed 179  failed 0  skipped 3
```

The 3 skipped tests are T-PER-017 and T-PER-018 (target only) and T-BRG-032 (needs a real Mosquitto broker, not installed on the test host).

### TARGET STEPS (pending, not yet run)

3. Cross-build and copy to the guest:

```sh
source ~/qnx800/qnxsdp-env.sh
make qnx ARCH=x86_64
scp build/x86_64/steled root@\$GUEST:/tmp/
```

The `qnx` make target does not exist yet. `steled` is not written. Output goes to `docs/evidence/codelab/step3-build.log`.

## Step 4: Start steled

### TARGET STEPS (pending, not yet run)

```sh
# in the guest, as root
/tmp/steled -m /pps -p /var/stele -S group:50 -U 450:450 -n qemu1 -D -v &
ls /pps
pidin -p steled
```

Expected: `ls /pps` works and `pidin` shows a non-zero user ID. Real output goes to `docs/evidence/codelab/step4-steled.log`. The `pidin` options are to be verified against SDP 8.0.

## Step 5: Run the app unchanged

### HOST (simulator stand-in)

There is no real `/pps` on the host. The simulator runs the HVAC scenario against Stele's real object tree in one process and records what happened.

1. Run the simulator for 12 virtual seconds and write the event stream and a recording:

```sh
build/host/bin/stele-sim hvac --seed 7 --duration 12 \\
    --events file:/tmp/hvac-events.jsonl --record /tmp/hvac.stelerec
```

Expected:

```text
stele-sim: Stele host simulator (mode sim): in-process tree, virtual clock.
stele-sim: this is not QNX, there is no real /pps and no real-time scheduling.
stele-sim: scenario=hvac seed=7 loops=1 duration=12.0s writes=63 reads=25
stele-sim: events: 132 sent, 0 split, 0 cut, 0 too big, 0 send errors
```

2. Check that the run is repeatable. The same seed gives the same file as the one committed in the repository:

```sh
cmp /tmp/hvac.stelerec tests/data/hvac-session.stelerec && echo identical
```

Expected: `identical`

3. Print what the recording would write to `/pps`, without writing anything:

```sh
build/host/bin/stele-replay -n -s 0 /tmp/hvac.stelerec | head -8
```

Expected:

```text
create dir /pps/demo
create dir /pps/demo/hvac
create obj /pps/demo/hvac/control
write /pps/demo/hvac/control setpoint_c:n:22.0 fan:n:1 mode::auto
create obj /pps/demo/hvac/status
write /pps/demo/hvac/status temp_c:n:21.5 setpoint_c:n:22.0 fan:n:1 mode::auto ac:b:false
create obj /pps/demo/hvac/zone2
write /pps/demo/hvac/zone2 temp_c:n:20.8
```

### Watch it in the inspector

4. In one terminal start the inspector on loopback ports:

```sh
python3 tools/stele-inspect/server.py --udp 127.0.0.1:15599 --http 127.0.0.1:18088
```

5. In a second terminal send the recording to it:

```sh
python3 tools/stele-inspect/feed.py --to 127.0.0.1:15599 tests/data/hvac-session.stelerec
```

Expected:

```text
feed: sent 132 events, left out 0
```

6. Check that the server received every event:

```sh
curl -s http://127.0.0.1:18088/api/status | cut -c1-60
```

Expected (the start of the line):

```text
{"received":132,"malformed":0,"last_event_age":1.017,"lost":
```

The `last_event_age` value differs on every run. Then open <http://127.0.0.1:18088> in a browser. This draft did not check the page by eye in this run; screenshots from earlier work are in [docs/evidence/ui/](../docs/evidence/ui/README.md). Stop the server with Ctrl-C.

### TARGET STEPS (pending, not yet run)

7. On the guest, run the unchanged 7.1-style HVAC trio against `steled` and watch `hvac-panel` print `temp_c:n:` lines. The apps are planned in `demo/hvac/` and do not exist yet. Real output goes to `docs/evidence/codelab/step5-hvac.log`.

## Step 6: Crash and recover

### HOST (simulator stand-in, real journal)

The simulator can use Stele's real journal and drop the in-memory tree halfway, like a crash, then recover from disk.

1. Run it:

```sh
build/host/bin/stele-sim hvac --seed 7 --duration 20 --persist /tmp/stele-state --crash \\
    --events file:/tmp/crash-events.jsonl
```

Expected last two lines:

```text
stele-sim: persistence: 41 j, 2 cp, 2 rc (clean=0), 0 errors
stele-sim: events: 258 sent, 0 split, 0 cut, 0 too big, 0 send errors
```

2. Look at the two recovery events:

```sh
grep -o '"k":"rc"[^}]*' /tmp/crash-events.jsonl | cut -c1-120
```

Expected:

```text
"k":"rc","boot":1,"gen":0,"replayed":0,"torn":0,"result":"ok","quarantine":null,"clean":true
"k":"rc","boot":2,"gen":1,"replayed":58,"torn":0,"result":"ok","quarantine":null,"clean":false
```

The second line means: the second start found an unclean stop, replayed 58 journal records and found no torn record. This is a simulated crash on a Linux file system. It says nothing about a real `kill -9` or power cut on QNX.

### TARGET STEPS (pending, not yet run)

3. Write a value, kill the server and restart it:

```sh
echo "setpoint_c:n:21.0" >> /pps/demo/hvac/control
kill -9 \$(pidin -p steled ...)   # exact pidin/slay usage to be verified against SDP 8.0
# restart loop from qnx/stele-start.sh (planned)
cat /pps/demo/hvac/control
```

Expected: the value `setpoint_c:n:21.0` is still there. Descriptors do not survive a restart (PPS-COMPAT deviation D-10), so apps need a reopen loop. Real output goes to `docs/evidence/codelab/step6-crash.log`. The `qnx/stele-start.sh` script does not exist yet.

## Step 7: Bridge to MQTT

### HOST (dry run, no broker)

Mosquitto is not installed on the machine used for this draft, so the bridge was run with `-n` (dry run): it reads objects and prints what it would publish, and connects to nothing. The bridge here reads plain files in a folder that stand in for `/pps`.

1. Make a stand-in folder with one object, and a config file:

```sh
mkdir -p /tmp/fakepps/demo/hvac
printf '@status\ntemp_c:n:21.5\nsetpoint_c:n:22.0\nfan:n:1\nmode::auto\n' > /tmp/fakepps/demo/hvac/status
touch '/tmp/fakepps/demo/hvac/.all?delta'
cat > /tmp/fakepps/bridge.conf <<'EOF'
[bridge]
mount = /tmp/fakepps
label = qemu1

[export]
path = /tmp/fakepps/demo/hvac/**

[mqtt]
enabled = yes
broker = 127.0.0.1:1883
EOF
```

The empty file `.all?delta` is what the bridge's test suite uses to stand in for the PPS directory stream.

2. Run the bridge for two seconds:

```sh
timeout 2 build/host/bin/stele-bridge -c /tmp/fakepps/bridge.conf -n -D -v 2>&1 | grep 'would publish'
```

Expected:

```text
stele-bridge: would publish stele/qemu1/state/demo/hvac/status/temp_c retain=1 qos=1 bytes=4 payload=21.5
stele-bridge: would publish stele/qemu1/state/demo/hvac/status/setpoint_c retain=1 qos=1 bytes=4 payload=22.0
stele-bridge: would publish stele/qemu1/state/demo/hvac/status/fan retain=1 qos=1 bytes=1 payload=1
stele-bridge: would publish stele/qemu1/state/demo/hvac/status/mode retain=1 qos=1 bytes=4 payload=auto
```

These are the topic names from [docs/BRIDGES.md](../docs/BRIDGES.md) §3.2. The bridge's MQTT client was tested only against an in-process fake broker, not against Mosquitto.

### TARGET STEPS (pending, not yet run)

3. With a real broker (`sudo apt install mosquitto mosquitto-clients`, and a demo config with `listener 1883` and `allow_anonymous true`, for a host-only lab network) and the bridge on the guest:

```sh
mosquitto_sub -h 127.0.0.1 -t 'stele/qemu1/state/#' -v     # host
stele-bridge -c /etc/stele/bridge.conf -D -v                # guest
```

Expected: `stele/qemu1/state/demo/hvac/status/temp_c 21.5` style lines. Real output goes to `docs/evidence/codelab/step7-mqtt.log`. The demo `mosquitto.conf` and `qnx/bridge.conf` do not exist yet.

## Step 8: Move one consumer off PPS

### TARGET STEPS (pending, not yet run)

```sh
mosquitto_pub -h 127.0.0.1 -t 'stele/qemu1/set/demo/hvac/control/setpoint_c' -m 23.0
```

Expected: the setpoint object on the guest changes. Needs the inbound allowlist in the bridge config and a running `steled`. Real output goes to `docs/evidence/codelab/step8-inbound.log`.

## Step 9: Optional, mirror into QPP

### TARGET STEPS (pending, not yet run)

The QPP mirror is a stretch item and is **not implemented**. If it is built, the check is `cat '/dev/qpp/stele/demo/hvac/status/temp_c?text'`. Output would go to `docs/evidence/codelab/step9-qpp.log`. If it is dropped, this step is removed.

## Step 10: Audit your own code

### HOST

Find the PPS paths and options your code uses, then check each against [docs/PPS-COMPAT.md](../docs/PPS-COMPAT.md). This example uses a two-line sample file:

```sh
cat > /tmp/myapp.c <<'EOF'
#include <fcntl.h>
int main(void) {
    int fd = open("/pps/demo/hvac/status?wait,delta", O_RDONLY);
    int g = open("/pps/media/.all?deltadir,f=title", O_RDONLY);
    (void)fd; (void)g; return 0;
}
EOF
grep -rnoE '"/pps[^"]*"' /tmp/myapp.c
grep -rnoE '[?][a-z]+([=,][a-z0-9=,]+)*' /tmp/myapp.c
```

Expected:

```text
3:"/pps/demo/hvac/status?wait,delta"
4:"/pps/media/.all?deltadir,f=title"
3:?wait,delta
4:?deltadir,f=title
```

Look up each option (`wait`, `delta`, `deltadir`, `f=`) in the PPS-COMPAT matrix and write down its status and its "Verified" column. At the time of writing that column says `no` for rows that need QNX.

## Step 11: Wrap-up

- Stage 1 (run unchanged) is **not demonstrated yet**: it needs `steled` on QNX 8.0.
- Stage 2 (bridge) has run as a dry run on the host only.
- Clean up host files: `rm -rf /tmp/hvac* /tmp/crash-events.jsonl /tmp/stele-state /tmp/fakepps /tmp/myapp.c`.
