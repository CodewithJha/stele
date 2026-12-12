# Kernel trace of a ?wait reader released by a deferred reply

What this shows: a client that reads `/pps/trace/w?wait` blocks inside `steled` without a reply (`_RESMGR_NOREPLY`, [ARCHITECTURE.md](../../ARCHITECTURE.md) section 6.3). The kernel shows the client as REPLY-blocked. A later write makes `steled` call `MsgReply()` on the stored receive ID, and the client becomes READY. Nothing else wakes it.

Captured on the QNX 8.0 x86_64 guest (QEMU, TCG, 2 CPUs) with `tracelogger` on the guest and decoded with `traceprinter` from the SDP on the host. Reproduce with `qnx/trace-wait.sh docs/evidence/trace` (needs the SDP and the guest ssh key; it boots its own image in a temporary directory and stops QEMU at the end).

## Files

| File | What it is |
|---|---|
| `wait.kev` | the raw trace, 1,094,229 bytes. Interrupt events are filtered out (`tracelogger -F2`), 3 s of logging |
| `traceprinter-excerpt.txt` | the relevant events cut out of the full decode by `qnx/trace-wait-excerpt.py` (the full decode is 68,220 lines and is not kept; `KEEP_FULL=1` keeps it) |
| `guest-run.log` | what the guest script printed: the three pids, the reader's output and its result line |
| `pids.txt` | steled, reader and writer pids used for the excerpt |
| `build.log` | output of the image build |

Command used on the guest: `tracelogger -F2 -s 3 -f /dev/shmem/wait.kev`. Decode: `traceprinter -f wait.kev -p 'e:%06e t:%014t CPU:%02C %-16Z:%-18z'`. In `t:` the three groups are seconds, milliseconds and microseconds since the start of the trace.

## This run

| Role | pid | What it did |
|---|---|---|
| `steled` | 290837 | resource manager on `/pps`; its thread 19 receives the requests |
| reader | 700441 | `ppsprobe readtmo '/pps/trace/w?wait' 8000 1`: reads the current value, then reads again and blocks |
| writer | 712730 | `sh -c 'echo a:n:2 >> /pps/trace/w'` |

`guest-run.log` has `rc=9 err=OK ms=1025`: the blocked read took 1025 ms and returned the 9 bytes `@w\na:n:2\n` (see its `reader output`).

## What to look for in `traceprinter-excerpt.txt`

Part 1, the reader blocks:

1. `t:0000.545.342us KER_CALL MSG_SENDV ... (0x00000101)` followed by `SND_MESSAGE rcvid:0x00000001 pid:290837`: the reader sends an `_IO_READ` (0x101) to steled. The `rcvid` is 1.
2. `t:0000.545.371us THREAD :THREPLY pid:700441 tid:1`: the reader is now REPLY-blocked. (`THREPLY` is the kernel's REPLY-blocked state.)
3. `REC_MESSAGE rcvid:0x00000001 pid:290837` and `KER_EXIT MSG_RECEIVEV rcvid:0x00000001`: steled thread 19 got the message.
4. `t:0000.545.699us THREAD :THRECEIVE pid:290837 tid:19`: steled thread 19 is back in `MsgReceive` after 0.3 ms. It did not reply to rcvid 1.
5. The earlier `KER_CALL MSG_REPLYV rcvid:0x00000001 status:0x00000009` at `t:0000.545.200us` is the first read, which returned the current value (9 bytes) at once. It is the contrast: the second read gets no reply.

Part 2, the write releases it:

1. `t:0001.564.342us MSG_SENDV ... (0x00020100)` and `SND_MESSAGE rcvid:0x00000002 pid:290837`: the writer (pid 712730) opens the object. A few messages later, `MSG_SENDV ... (0x00000102)` (`_IO_WRITE`) at `t:0001.565.556us` carries the data.
2. Between the write and the wake, steled thread 19 sends its own write to the file system (the journal, `THREPLY pid:290837 tid:19`, reply `rcvid:0x0012000b`). The persistent write completes first.
3. `t:0001.567.989us KER_CALL MSG_REPLYV rcvid:0x00000001 status:0x00000009` then `COMM :REPLY_MESSAGE tid:1 pid:700441` and `THREAD :THREADY pid:700441 tid:1` at `t:0001.568.000us`: the reply with the same `rcvid:0x00000001` and 9 bytes releases the reader.
4. `MSG_REPLYV rcvid:0x00000002 status:0x00000006` / `REPLY_MESSAGE pid:712730` at `t:0001.568.045us`: only then is the writer's request answered (6 bytes written).

The last line gives the REPLY-blocked time from the trace: 1.023 s (`THREPLY` at 0.545371 s, reply at 1.567999 s). `ppsprobe` measured 1025 ms.

Notes:

- The `rcvid` values (1 and 2) are reused by the kernel per connection, so match the pairs by time and by the pid in `SND_MESSAGE` / `REPLY_MESSAGE`, as above.
- The kernel-call lines (`KER_CALL`, `KER_EXIT`) do not name the calling thread. The excerpt keeps the ones next to a message event for a steled, reader or writer pid. Lines from different CPUs are interleaved and their timestamps can be slightly out of order.
- The pids differ on each run. The excerpt is generated from the pids the guest printed.
- Tracing runs under QEMU TCG. The times are not performance data.
