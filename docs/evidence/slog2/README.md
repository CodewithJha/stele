# steled slog2 logging on the QNX 8.0 guest

Captured on the QEMU guest (image built by qnx/build-image.sh, SDP 8.0, guest started with qnx/run-qemu.sh).
Raw output is in the two .txt files; nothing was edited except that they begin with a short header from the capture commands.

- slog2info-steled.txt: slog2info filtered for steled. Shows the boot instance (pid 290837, /pps, uid 450), a second instance started by hand with -vv on /pps2 (pid 835608), a third instance that failed with "locked by another steled" (pid 921623, written at the error level), and the "signal 15: stopping" / "stopped" lines when both running instances were stopped with slay.
- slog2info-buffer.txt: slog2info -b steled, the buffer set of one instance.

Notes: the two running instances were both stopped by one slay -s TERM call, so their stop lines carry the same second. The slog2info line format on this guest does not print the severity column, so these files show that the messages reach slog2 but not their severity numbers; the mapping is in sev_for() in src/qnx/main.c.
