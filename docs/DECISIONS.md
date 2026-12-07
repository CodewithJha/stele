# Decisions

Records where the docs conflict, are silent, or state a fact that I have not verified. Where two docs conflict, [ARCHITECTURE.md](ARCHITECTURE.md) wins. All entries are from Day 1 (2026-12-07), host-only work.

| ID | Date | Topic | Conflict or gap | Choice |
|---|---|---|---|---|
| D-01 | 2026-12-07 | Filter integer with a leading plus | `+` separates attribute specs in `?f=`, so `temp_c>+5` is ambiguous. | A literal leading plus is written `\+5`. |
| D-02 | 2026-12-07 | Out-of-range integer in a filter | PPS-COMPAT does not say what happens when the right side does not fit in a 64-bit integer. | Ordering operators return EINVAL. `=` and `!=` fall back to string comparison. An attribute that is not an integer never matches an integer comparison. |
| D-03 | 2026-12-07 | Attribute order | Docs do not fix the order attributes are listed in. | Insertion order. |
| D-04 | 2026-12-07 | Item-set separator (Q-08) | Open question in the Q-log. | The separator is the last byte of the value written with the `[i]` operation. `[i]` operations are stored with qualifier I. Reads show only `[n]`. |
| D-05 | 2026-12-07 | `@name` line in a write | Q-10 leaves open what a write with an `@` line does. | The line must name the object being written, otherwise EINVAL. |
| D-06 | 2026-12-07 | Object names | Docs reserve `.all`, `.notify` and similar. | All names starting with `.` are rejected as object names in the core. |
| D-07 | 2026-12-07 | Encoding names | Docs give no length limit. | At most 16 characters from `[a-z0-9]`. |
| D-08 | 2026-12-07 | Same-value write | Docs do not say whether setting an attribute to its current value is a change. | It is a write: a delta block is produced (T-UNIT-007). Deleting a missing attribute is a no-op. |
| D-09 | 2026-12-07 | `.all` behaviour | ARCHITECTURE describes `.all` briefly. | Opening queues the current listing. A purge queues `\|@.all` and then re-lists. Full mode uses full-object references. Waiting readers are woken in descending priority order. |
| D-10 | 2026-12-07 | Delta plus full read | ARCHITECTURE section 6.1. | Delta blocks come first, then the full object if its version moved. |
| D-11 | 2026-12-07 | Time source and threads | The core has no threads and no clock. | The caller passes `now_ns` and drives `stele_journal_tick()` for group fsync, automatic compaction (4 MiB or 65 536 records) and the 30 s retry. |
| D-12 | 2026-12-07 | Interrupted compaction (PERSISTENCE 6.2, rows 2 and 3) | The table says which files may exist, not how start-up finishes the job. | Recovery reads `journal.tmp` only in the cases the table lists. It then compacts again at start-up when it truncated, used `journal.tmp`, or found the previous run unclean. |
| D-13 | 2026-12-07 | Files beside the journal | `meta` and `LOCK` are named but their layout is not given. | `meta` is replaced through `meta.tmp`. `LOCK` holds the pid. Quarantine names are `quarantine/<file>.<gen>.<offset>.<boot>`. A whole file quarantined uses offset 0. |
| D-14 | 2026-12-07 | T-PER-016 memory | A 64 MiB data set does not fit the default 64 MiB `mem` limit with overhead. | The test raises `mem` to 96 MiB. Snapshot was 67 049 458 bytes, journal 4 225 325 bytes in 129 records. |
| D-15 | 2026-12-07 | T-PER-002 | The worked example appears in two tests. | T-UNIT-012 checks the codec. T-PER-002 checks the bytes of a real journal with a fixed clock and sequence 1204. |
| D-16 | 2026-12-07 | T-PC-004 to T-PC-009 | TESTING 6.1 defines only T-PC-001 to T-PC-003 for the host. T-PC-010, 020 and 021 are target-only. | T-PC-001 to T-PC-003 follow the docs. T-PC-004 to T-PC-007 are added by Stele. T-PC-008 and T-PC-009 are not defined anywhere and are not implemented. |
| D-17 | 2026-12-07 | T-PER-017, T-PER-018 | Need the QNX file system and a real power cut. | TAP `# SKIP` with the reason. A host part of T-PER-017 is reported as T-PER-017h. |
| D-18 | 2026-12-07 | Fuzz harnesses | CRC32 on every record. | The journal harness mostly exercises rejection paths. It appends data to a valid journal header but cannot build valid records by itself. Only an 8 to 20 s smoke run per target was done, not a real campaign. |

## Facts in the docs that I implemented as written and have not verified

- `fsync()` on a directory file descriptor works on QNX and makes directory entries durable (PERSISTENCE P-1, P-2). The core calls `fsync_dir` through the `stele_fs_ops` table. Only the fake file system and the host POSIX file system were used.
- `_IO_SYNC` semantics, and the behaviour of the guest file system under QEMU power cuts. Target-only.
- That SDP 8.0 ships no `pps` binary. The Day 1 check needs the SDP and was not done.
