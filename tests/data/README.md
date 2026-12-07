# Test data

## hvac-session.stelerec

A 12-second recording of the simulated HVAC trio (thermostat publisher,
controller, display subscriber), in the `.stelerec` format of
docs/INSPECTOR-UI.md section 7.1.

Provenance: generated on the host with

    build/host/bin/stele-sim hvac --seed 7 --duration 12 --record tests/data/hvac-session.stelerec

by the stele-sim of this commit. The simulator is deterministic: the same
binary, scenario, seed and duration always produce this exact file (the
virtual clock starts at the fixed t0 1796810400.0). The `hello` line says
`"mode":"sim"`: this is a host simulation, not a capture from QNX.

Checked by tests/py/test_sample_data.py (schema) and accepted by
`stele-replay -n`.

## inspector-session.stelerec

A 20-second simulated HVAC session with persistence, a crash and recovery,
used by the inspector UI tests (T-INS-007, T-INS-009) and for the screenshots
in docs/evidence/ui. It has journal events (j, cp, rc), wait and wake events,
sync reports and one purged descriptor.

Provenance: the first part is generated with

    mkdir /tmp/stele-sim-journal
    build/host/bin/stele-sim hvac --seed 7 --duration 20 --persist /tmp/stele-sim-journal --crash --record base.stelerec

(deterministic: same binary and seed give the same lines). The last ten lines
(dt 20.10 to 20.71) were appended by hand: one more descriptor that is
waiting and then purged (open, wt, pg, sync), a `lim` event, an MQTT link
that is connected, a QPP link that is off, and three topic-map entries from
`sim1/bridge`. stele-sim does not emit `pg`, `lim`, `br` or `map` yet, so
these lines are written to the schema in docs/INSPECTOR-UI.md section 3.3,
not captured from a run of the bridge. The `hello` line says `"mode":"sim"`.

Checked against the schema by tests/py/test_sample_data.py and accepted by
`stele-replay -n`.
