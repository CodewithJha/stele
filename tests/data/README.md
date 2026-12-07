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
