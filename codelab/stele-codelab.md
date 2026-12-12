# Move a 7.1 PPS HMI app to QNX 8.0 with Stele, then to QPP or MQTT

> The maintained version is the QNX codelab (claat format): [stele-pps-on-qnx8/stele-pps-on-qnx8.md](stele-pps-on-qnx8/stele-pps-on-qnx8.md). This file is kept as the GitHub-readable draft.

**Draft, run on a QNX 8.0 QEMU guest.** Steps marked **HOST** were run on a Linux host (raw log: [docs/evidence/codelab/host-steps.log](../docs/evidence/codelab/host-steps.log)). Steps marked **TARGET** were run on 2026-12-07 on a QNX SDP 8.0 guest under QEMU (TCG, no KVM); the raw logs are `docs/evidence/codelab/step1-boot.log` to `step8-inbound.log`, produced by [docs/evidence/codelab/target-steps.sh](../docs/evidence/codelab/target-steps.sh). Output shown below is copied from those logs. Step 9 (QPP) is not implemented and was not run. See [README.md](README.md) for the checklist.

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

What is built today: the portable core, `steled` (the QNX resource manager), the bridge, the replay tool, the HVAC demo apps, the simulator and the inspector. The HOST steps use the simulator in place of `steled`; the TARGET steps use the real `steled` on QNX 8.0 under QEMU. The one-way QPP mirror (step 9) is built and ran on the guest against a real QPP; rewriting an app for QPP is not done here.

## Step 1: Boot a QNX 8.0 QEMU target

### TARGET

1. Load the SDP environment and build a stock image (see [docs/BUILDING.md](../docs/BUILDING.md) §2 and §6; `mkqnximage --run` needs a bridge, so start QEMU with `qnx/run-qemu.sh`):

```sh
source ~/qnx800/qnxsdp-env.sh
mkdir -p ~/stele-vm && cd ~/stele-vm
mkqnximage --type=qemu --arch=x86_64 --noprompt --users=root:qnxuser \
           --ssh-ident=$HOME/.ssh/stele_vm_key.pub --build
cd - && qnx/run-qemu.sh ~/stele-vm 2223
```

2. Log in to the guest over SSH (`ssh -i ~/.ssh/stele_vm_key -p 2223 root@127.0.0.1`) and run `uname -a`. Real output ([step1-boot.log](../docs/evidence/codelab/step1-boot.log)):

```text
$ uname -a
QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64
```

## Step 2: Meet the 7.1 app and watch it fail

### TARGET

1. In the guest, run `ls /pps`, then run the unmodified HVAC apps (copied to `/tmp`). Real output ([step2-fail.log](../docs/evidence/codelab/step2-fail.log)):

```text
$ ls /pps
ls: /pps: No such file or directory
$ /tmp/demo-hvac-hvac-ctl 22 1 auto
hvac-ctl: open: No such file or directory
$ /tmp/demo-hvac-hvac-panel 2
hvac-panel: open: No such file or directory
```

The apps are plain `open()`, `read()` and `write()` code from [demo/hvac/](../demo/hvac/). A stock 8.0 image has no `/pps`, so they fail on the first `open()`.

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

Expected last line (from a fresh run on 2026-12-11; the count changes as tests are added):

```text
TOTAL tests run 224  passed 221  failed 0  skipped 3
```

The 3 skipped tests are T-PER-017 and T-PER-018 (target only) and T-BRG-032 (needs a real Mosquitto broker, not installed on the test host). If your host has no `make`, install GNU make first.

### TARGET

3. Cross-build and copy to the guest. The build uses `-Werror`; the output below is the end of the real run ([step3-build.log](../docs/evidence/codelab/step3-build.log)):

```sh
source ~/qnx800/qnxsdp-env.sh
make qnx
scp -i ~/.ssh/stele_vm_key -P 2223 build/qnx-x86_64/bin/steled build/qnx-x86_64/bin/ppsprobe \
    build/qnx-x86_64/bin/stele-bridge root@127.0.0.1:/tmp/
```

```text
$ ls -l build/qnx-x86_64/bin/steled build/qnx-x86_64/bin/stele-bridge build/qnx-x86_64/bin/stele-replay
-rwxr-xr-x 1 box box 285744 Dec  7 20:46 build/qnx-x86_64/bin/stele-bridge
-rwxr-xr-x 1 box box 380520 Dec  7 20:46 build/qnx-x86_64/bin/stele-replay
-rwxr-xr-x 1 box box 524120 Dec  7 20:46 build/qnx-x86_64/bin/steled
copied
```

## Step 4: Start steled

### TARGET

```sh
# in the guest, as root
mkdir -p /var/stele && chown 450:450 /var/stele && chmod 700 /var/stele
(/tmp/steled -m /pps -p /var/stele -S group:50 -U 450:450 -n qemu1 -D -v > /tmp/steled.log 2>&1 &)
ls -a /pps
pidin -p steled -F '%a %n uid=%U gid=%V euid=%W egid=%X'
```

Real output ([step4-steled.log](../docs/evidence/codelab/step4-steled.log)): `steled` started as root, dropped to user 450, and serves `/pps`.

```text
$ ls -a /pps
.
..
.all
.notify
$ pidin -p steled -F '%a %n uid=%U gid=%V euid=%W egid=%X'
     pid name                          uid=       uid gid=       gid euid=      euid egid=      egid
 1036310 tmp/steled                    uid=       450 gid=       450 euid=       450 egid=       450
$ head -n 4 /tmp/steled.log
steled: serving /pps (uid 450, sync group:50, recovery clean)
```

(The `pidin` header repeats the field names; the numbers are the user and group IDs.)

## Step 5: Run the app unchanged

### HOST (simulator stand-in)

There is no real `/pps` on the host. The simulator runs the HVAC scenario against Stele's real object tree in one process and records what happened.

1. Run the simulator for 12 virtual seconds and write the event stream and a recording:

```sh
build/host/bin/stele-sim hvac --seed 7 --duration 12 \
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

### TARGET

7. On the guest, run the unchanged HVAC trio against `steled` (sources in [demo/hvac/](../demo/hvac/); they only use `open`, `read`, `write` and `poll`):

```sh
(/tmp/demo-hvac-hvac-sim 9 > /tmp/sim.out 2>&1 &) ; (/tmp/demo-hvac-hvac-panel 9 > /tmp/panel.out 2>&1 &)
sleep 1; /tmp/demo-hvac-hvac-ctl 18 2 cool; sleep 9; cat /tmp/panel.out
```

Real output ([step5-hvac.log](../docs/evidence/codelab/step5-hvac.log)): the panel prints a status block per change. After `hvac-ctl` sets the setpoint to 18, the temperature walks down one degree per second. Two of the 11 blocks:

```text
--- status change
@status
temp_c:n:22.0
setpoint_c:n:18.0
fan:n:2
mode::cool
ac:b:true
--- status change
@status
temp_c:n:18.0
setpoint_c:n:18.0
fan:n:2
mode::cool
ac:b:false
```

## Step 6: Crash and recover

### HOST (simulator stand-in, real journal)

The simulator can use Stele's real journal and drop the in-memory tree halfway, like a crash, then recover from disk.

1. Run it:

```sh
build/host/bin/stele-sim hvac --seed 7 --duration 20 --persist /tmp/stele-state --crash \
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

### TARGET

3. On the image built by `qnx/build-image.sh` (`steled` is started at boot by `qnx/stele-start.sh`, which restarts it if it dies), write a value, kill the server with `SIGKILL` and read the value back:

```sh
echo 'setpoint_c:n:21.0' >> /pps/demo/hvac/control
slay -s KILL steled; sleep 4
pidin -p steled -F '%a %n uid=%U'
cat /pps/demo/hvac/control
```

Real output ([step6-crash.log](../docs/evidence/codelab/step6-crash.log)): the process ID changed (290837 before, 13852693 after), the user ID is still 450, and the value is still there:

```text
  290837 system/bin/steled    uid=       450
13852693 system/bin/steled    uid=       450
@control
setpoint_c:n:21.0
fan:n:1
mode::auto
```

Descriptors do not survive a restart (PPS-COMPAT deviation D-10), so apps need a reopen loop. The torture and power-cut runs are in [docs/TESTING.md](../docs/TESTING.md) §9.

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

### TARGET

3. Mosquitto is not installed on the test host, so the target run uses `tests/support/minibroker.py`, a small MQTT 3.1.1 broker written for these tests (it implements what the bridge uses, and nothing else). **This is not Mosquitto**; the bridge has not been run against Mosquitto. The broker runs on the host and the guest reaches it at `10.0.2.2`. The bridge config exports `/pps/demo/hvac/**`; the loader refuses an inbound path that is also exported, so step 8 uses a second config.

```sh
python3 tests/support/minibroker.py -p 18831          # host, prints every packet
stele-bridge -D -v -c /tmp/bridge.conf                  # guest
printf 'temp_c:n:22.4\n' >> /pps/demo/hvac/status        # guest, a few seconds later
```

Real output ([step7-mqtt.log](../docs/evidence/codelab/step7-mqtt.log), full packet log [step7-broker-full.log](../docs/evidence/codelab/step7-broker-full.log)); the broker received these retained QoS 1 publications (shortened):

```text
topic stele/qemu1/state/demo/hvac/status/temp_c      payload 21.5  qos 1 retain
topic stele/qemu1/state/demo/hvac/status/setpoint_c  payload 21.0  qos 1 retain
topic stele/qemu1/state/demo/hvac/status/mode        payload auto  qos 1 retain
...
topic stele/qemu1/state/demo/hvac/status/temp_c      payload 22.4  qos 1 retain   (after the write)
```

## Step 8: Move one consumer off PPS

### TARGET

Second bridge config on the guest: no `[export]`, and `[inbound]` with `allow = /pps/demo/hvac/control enc=n`. The test broker stands in for `mosquitto_pub` and delivers one message:

```sh
echo 'pub stele/qemu1/set/demo/hvac/control/setpoint_c 23.0' | python3 tests/support/minibroker.py ...   # host
cat /pps/demo/hvac/control                                                                                # guest
```

Real output ([step8-inbound.log](../docs/evidence/codelab/step8-inbound.log)): the setpoint was `21.0` before and is `23.0` after, and the bridge counted one inbound message (`inbound=1`).

The two configs were needed because the bridge refused an inbound path inside an exported directory (D-87). Since D-92 one config can export `object = /pps/demo/hvac/status` and allow `/pps/demo/hvac/control` inbound (BRIDGES section 5). That combined config is covered by T-BRG-034 on the guest ([brg-final.tap](../docs/evidence/bridge/brg-final.tap)); the codelab step itself was not re-run with it.

```text
@control                          @control
setpoint_c:n:21.0     -->         setpoint_c:n:23.0
fan:n:1                           fan:n:1
mode::auto                        mode::auto
```

## Step 9: Optional, mirror into QPP

### TARGET

The mirror was built and run on the QNX 8.0 QEMU guest against a real QPP 1.1.0, built from its own repository (commit `b5ca892`) and copied in at run time. Bridge config, with MQTT off:

```ini
[bridge]
mount = /pps-qpp-demo
label = qppdemo

[export]
path = /pps-qpp-demo/demo/**

[mqtt]
enabled = no

[qpp]
enabled = yes
mount = /dev/qpp-demo
root = /dev/qpp-demo/stele
```

```bash
# On the host: build QPP from its own repository (not part of Stele), copy it to the guest
source ~/qnx800/qnxsdp-env.sh
git clone https://github.com/qnx/qnx-posix-publish-subscribe qpp-src   # the run used commit b5ca892
make -C qpp-src -j3                                                   # builds qpp-src/qpp/nto/x86_64/o/qpp
scp -P 2222 qpp-src/qpp/nto/x86_64/o/qpp root@127.0.0.1:/tmp/qpp
scp -P 2222 demo/qpp-mirror-demo.sh root@127.0.0.1:/tmp/
# On the guest: the script starts its own QPP, steled and bridge, then stops them
QPP=/tmp/qpp STELED=/tmp/steled BRIDGE=/tmp/stele-bridge sh /tmp/qpp-mirror-demo.sh
```

Real output ([qpp-mirror-demo.out](../docs/evidence/qpp/qpp-mirror-demo.out), trimmed to the key lines):

```text
== QPP tree under /dev/qpp-demo/stele/demo
/dev/qpp-demo/stele/demo:
hvac
lobby

/dev/qpp-demo/stele/demo/hvac:
name
on
temp_c
hvac/temp_c = 21.500000   (datatype double)
hvac/on = true   (datatype boolean)
hvac/name = kitchen   (datatype string)
lobby/temp_c = 19.250000   (datatype double)

== change a value, then delete an object in PPS
hvac/temp_c = 23.000000
/dev/qpp-demo/stele/demo:
hvac

== QPP service stopped and started again: the mirror writes the state again
mirror back after about 6 s
hvac/temp_c = 23.000000
```

The guest tests pass 8 of 8 ([qpp-mirror-guest.tap](../docs/evidence/qpp/qpp-mirror-guest.tap)). Limits: QEMU only; names with `.` or `?` are refused by QPP; the datatype is spelled `boolean`; QPP's string size limit was not found (4000 bytes held).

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

- Stage 1 (run unchanged) ran on a QNX 8.0 QEMU guest: the three HVAC apps worked against `steled` (step 5).
- Stage 2 (bridge) ran on the guest against a test broker written for this project, in both directions (steps 7 and 8). It has not run against Mosquitto.
- Stage 3 (QPP): the one-way mirror ran on the guest against a real QPP 1.1.0 (step 9). No app was rewritten for QPP.
- These runs used QEMU with software emulation. They say nothing about speed.
- Clean up host files: `rm -rf /tmp/hvac* /tmp/crash-events.jsonl /tmp/stele-state /tmp/fakepps /tmp/myapp.c`.
