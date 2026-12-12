#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""T-PC-020 and T-PC-021: power cut of the QNX guest (docs/TESTING.md section 6.2).

Each cycle boots the guest from the same disk image, starts steled (which
recovers), runs "torture verify" against an oracle kept on the HOST, then runs
"torture write" over ssh and streams its ACK lines to the host. After a random
delay the QEMU process is killed with SIGKILL. The guest gets no chance to
flush anything; data that already reached QEMU's disk file stays, which is the
closest free simulation of a power cut (it does not tear sectors).

Oracle (never steled's own state):
  --sync always   every ACK line the host received; the verifier requires each
                  object's seq to be at least its highest ACK (T-PC-020).
  --sync group:50 the seq values verified in the previous cycle; they must not
                  go backwards (T-PC-021). Sums and prefix order are always checked.

Usage: qemu_torture.py --vm VMDIR --port 2222 --sync always --budget 900 --log OUT.log
VMDIR is a mkqnximage output directory that already holds /tmp/steled and /tmp/torture.
"""
import argparse, os, random, re, signal, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SSH = ["ssh", "-i", "/tmp/stele_vm_key", "-o", "StrictHostKeyChecking=no",
       "-o", "UserKnownHostsFile=/dev/null", "-o", "LogLevel=ERROR", "-o", "BatchMode=yes",
       "-o", "ConnectTimeout=5", "-o", "ServerAliveInterval=5", "-o", "ServerAliveCountMax=3"]
MNT, PD = "/pps-pc", "/tmp/stele-pc"


def log(f, s):
    print(s, flush=True)
    f.write(s + "\n")
    f.flush()


def ssh(port, cmd, stdin=None, timeout=120):
    return subprocess.run(SSH + ["-p", str(port), "root@127.0.0.1", cmd], input=stdin,
                          capture_output=True, text=True, timeout=timeout)


def boot(vm, port):
    q = subprocess.Popen([os.path.join(ROOT, "qnx/run-qemu.sh"), vm, str(port)],
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    t0 = time.time()
    while time.time() - t0 < 300:
        if q.poll() is not None:
            raise RuntimeError("qemu exited")
        try:
            if ssh(port, "echo up", timeout=15).stdout.strip() == "up":
                return q, time.time() - t0
        except subprocess.TimeoutExpired:
            pass
        time.sleep(3)
    q.kill()
    raise RuntimeError("guest did not come up in 300 s")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--vm", required=True)
    ap.add_argument("--port", type=int, default=2222)
    ap.add_argument("--sync", default="always")
    ap.add_argument("--budget", type=int, default=900)
    ap.add_argument("--min", type=float, default=2)
    ap.add_argument("--max", type=float, default=20)
    ap.add_argument("--log", required=True)
    a = ap.parse_args()
    test = "T-PC-020" if a.sync == "always" else "T-PC-021"
    f = open(a.log, "w")
    log(f, "# %s power cut, steled -S %s, QEMU SIGKILL, vm=%s, %s" % (test, a.sync, a.vm, time.strftime("%F %T UTC", time.gmtime())))
    acks = {}        # highest ACK per object seen on the host (oracle, always mode)
    floor = {}       # previous verified seq (oracle, group mode)
    cycles = bad_cycles = total_acks = verified_objs = bad_objs = 0
    start = time.time()
    while time.time() - start < a.budget:
        cycles += 1
        q, boot_s = boot(a.vm, a.port)
        try:
            oracle = floor if a.sync != "always" else acks
            ack_in = "".join("ACK o%02d %d\n" % (i, k) for i, k in sorted(oracle.items()))
            r = ssh(a.port, "slay -s KILL steled >/dev/null 2>&1; "
                    "/tmp/steled -m %s -p %s -S %s </dev/null >/dev/null 2>&1; i=0; while [ ! -e %s/.all ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done; "
                    "/tmp/torture verify %s -" % (MNT, PD, a.sync, MNT, MNT), stdin=ack_in)
            summ = [l for l in r.stdout.splitlines() if l.startswith("verify:")]
            m = re.search(r"present=(\d+) absent=(\d+) bad=(\d+) back=(\d+) nonprefix=(\d+)", summ[-1]) if summ else None
            if not m:
                log(f, "cycle %d: verify did not run: rc=%s %s %s" % (cycles, r.returncode, r.stdout[-300:], r.stderr[-300:]))
                bad_cycles += 1
                break
            present, absent, nbad, nback, npre = map(int, m.groups())
            verified_objs += present
            bad_objs += nbad + nback + npre
            if r.returncode != 0:
                bad_cycles += 1
                log(f, "cycle %d: VERIFY FAILED\n%s" % (cycles, r.stdout))
            for l in r.stdout.splitlines():
                mm = re.match(r"o(\d+) (\d+) sum ok", l)
                if mm:
                    floor[int(mm.group(1))] = int(mm.group(2))
            # now write, streaming ACKs to the host, then pull the plug
            w = subprocess.Popen(SSH + ["-p", str(a.port), "root@127.0.0.1", "/tmp/torture write " + MNT],
                                 stdout=subprocess.PIPE, text=True)
            delay = random.uniform(a.min, a.max)
            t_end = time.time() + delay
            n = 0
            os.set_blocking(w.stdout.fileno(), False)
            buf = ""
            while time.time() < t_end:
                try:
                    chunk = os.read(w.stdout.fileno(), 65536).decode()
                except BlockingIOError:
                    time.sleep(0.05)
                    continue
                if not chunk:
                    break
                buf += chunk
                *lines, buf = buf.split("\n")
                for l in lines:
                    mm = re.match(r"ACK o(\d+) (\d+)$", l)
                    if mm:
                        i, k = int(mm.group(1)), int(mm.group(2))
                        acks[i] = max(acks.get(i, 0), k)
                        n += 1
            os.killpg(q.pid, signal.SIGKILL)       # the power cut
            w.kill()
            w.wait()
            q.wait()
            total_acks += n
            log(f, "cycle %d: boot %.0f s, verify: present=%d absent=%d bad=%d back=%d nonprefix=%d | wrote for %.1f s, %d ACKs received, then QEMU killed" %
                (cycles, boot_s, present, absent, nbad, nback, npre, delay, n))
        except Exception as e:
            log(f, "cycle %d: error %r" % (cycles, e))
            bad_cycles += 1
            try:
                os.killpg(q.pid, signal.SIGKILL)
            except Exception:
                pass
            break
    log(f, "%s done: cycles=%d acks_received=%d objects_verified=%d corrupt_or_lost=%d failed_cycles=%d budget=%ds" %
        (test, cycles, total_acks, verified_objs, bad_objs, bad_cycles, a.budget))
    return 0 if bad_cycles == 0 and bad_objs == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
