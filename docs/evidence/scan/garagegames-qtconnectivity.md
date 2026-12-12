# PPS usage scan: garagegames-qtconnectivity

Static source scan only. It identifies PPS features in use; it does not show that an application builds or runs unchanged on Stele.

- Repository: <https://github.com/GarageGames/Qt>
- Commit: `b19c6600decc808aaf0760d53c936aadebc2f64f`
- License: Qt Commercial OR LGPL-2.1 OR LGPL-3; LICENSE.LGPLv21, LICENSE.LGPLv3
- Files scanned: 196; PPS-related files: 5
- Status source: `../../PPS-COMPAT.md`; heuristic matches are labelled below.
- Reports contain file paths, line numbers and matched tokens only; no third-party source is included.

## Totals

| Features found | Occurrences | Heuristic occurrences | Supported | Partial | Not supported | Unknown |
|---:|---:|---:|---:|---:|---:|---:|
| 5 | 118 | 0 | 2 | 0 | 3 | 0 |

## Features

| Scanner feature | Matrix row | Matrix status | Scanner status | Occurrences | Heuristic |
|---|---|---|---|---:|---:|
| PPS object path under /pps | [C-01](../../PPS-COMPAT.md) (Objects as files under a mount point) | Supported | supported | 10 | 0 |
| Special object .all in full mode | [C-30](../../PPS-COMPAT.md) (`.all` in full mode) | Supported | supported | 1 | 0 |
| pps_decoder_* API | [C-60](../../PPS-COMPAT.md) (Encoding and decoding API (`pps_encoder_*`, `pps_decoder_*`)) | Not planned | not supported | 72 | 0 |
| pps_encoder_* API | [C-60](../../PPS-COMPAT.md) (Encoding and decoding API (`pps_encoder_*`, `pps_decoder_*`)) | Not planned | not supported | 32 | 0 |
| pps.h, libpps or -lpps dependency | [C-60](../../PPS-COMPAT.md) (Encoding and decoding API (`pps_encoder_*`, `pps_decoder_*`)) | Not planned | not supported | 3 | 0 |

## Occurrences

### PPS object path under /pps (C-01)

Stele status: **supported** (matrix: Supported).

- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:93`: `/pps`
- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:96`: `/pps`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:94`: `/pps`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:99`: `/pps`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:170`: `/pps`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:193`: `/pps`
- `src/bluetooth/qnx/ppshelpers.cpp:48`: `/pps`
- `src/bluetooth/qnx/ppshelpers.cpp:49`: `/pps`
- `src/bluetooth/qnx/ppshelpers.cpp:50`: `/pps`
- `src/bluetooth/qnx/ppshelpers.cpp:51`: `/pps`

### Special object .all in full mode (C-30)

Stele status: **supported** (matrix: Supported).

- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:93`: `.all`

### pps_decoder_* API (C-60)

Stele status: **not supported** (matrix: Not planned).

- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:157`: `pps_decoder_t`
- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:158`: `pps_decoder_initialize`
- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:171`: `pps_decoder_get_bool`
- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:172`: `pps_decoder_get_int`
- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:173`: `pps_decoder_get_int`
- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:174`: `pps_decoder_get_int`
- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:175`: `pps_decoder_push`
- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:178`: `pps_decoder_get_string`
- `src/bluetooth/qbluetoothdevicediscoveryagent_qnx.cpp:182`: `pps_decoder_cleanup`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:105`: `pps_decoder_t`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:106`: `pps_decoder_initialize`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:112`: `pps_decoder_cleanup`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:117`: `pps_decoder_get_bool`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:126`: `pps_decoder_cleanup`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:183`: `pps_decoder_t`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:184`: `pps_decoder_initialize`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:194`: `pps_decoder_get_bool`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:195`: `pps_decoder_get_bool`
- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:196`: `pps_decoder_cleanup`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:258`: `pps_decoder_t`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:259`: `pps_decoder_initialize`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:265`: `pps_decoder_cleanup`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:269`: `pps_decoder_push`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:272`: `pps_decoder_get_string`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:327`: `pps_decoder_pop`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:329`: `pps_decoder_push`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:331`: `pps_decoder_get_string`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:383`: `pps_decoder_cleanup`
- `src/bluetooth/qnx/ppshelpers.cpp:203`: `pps_decoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:204`: `pps_decoder_initialize`
- `src/bluetooth/qnx/ppshelpers.cpp:205`: `pps_decoder_parse_pps_str`
- `src/bluetooth/qnx/ppshelpers.cpp:206`: `pps_decoder_push`
- `src/bluetooth/qnx/ppshelpers.cpp:210`: `pps_decoder_get_string`
- `src/bluetooth/qnx/ppshelpers.cpp:213`: `pps_decoder_get_string`
- `src/bluetooth/qnx/ppshelpers.cpp:216`: `pps_decoder_get_string`
- `src/bluetooth/qnx/ppshelpers.cpp:221`: `pps_decoder_get_string`
- `src/bluetooth/qnx/ppshelpers.cpp:225`: `pps_decoder_get_string`
- `src/bluetooth/qnx/ppshelpers.cpp:229`: `pps_decoder_get_int`
- `src/bluetooth/qnx/ppshelpers.cpp:234`: `pps_decoder_type`
- `src/bluetooth/qnx/ppshelpers.cpp:236`: `pps_decoder_get_string`
- `src/bluetooth/qnx/ppshelpers.cpp:239`: `pps_decoder_push`
- `src/bluetooth/qnx/ppshelpers.cpp:240`: `pps_decoder_goto_index`
- `src/bluetooth/qnx/ppshelpers.cpp:241`: `pps_decoder_length`
- `src/bluetooth/qnx/ppshelpers.cpp:244`: `pps_decoder_type`
- `src/bluetooth/qnx/ppshelpers.cpp:246`: `pps_decoder_name`
- `src/bluetooth/qnx/ppshelpers.cpp:247`: `pps_decoder_get_string`
- `src/bluetooth/qnx/ppshelpers.cpp:251`: `pps_decoder_name`
- `src/bluetooth/qnx/ppshelpers.cpp:253`: `pps_decoder_get_double`
- `src/bluetooth/qnx/ppshelpers.cpp:257`: `pps_decoder_next`
- `src/bluetooth/qnx/ppshelpers.cpp:264`: `pps_decoder_cleanup`
- `src/bluetooth/qnx/ppshelpers.cpp:314`: `pps_decoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:315`: `pps_decoder_initialize`
- `src/bluetooth/qnx/ppshelpers.cpp:317`: `pps_decoder_parse_pps_str`
- `src/bluetooth/qnx/ppshelpers.cpp:318`: `pps_decoder_push`
- `src/bluetooth/qnx/ppshelpers.cpp:319`: `pps_decoder_type`
- `src/bluetooth/qnx/ppshelpers.cpp:322`: `pps_decoder_get_string`
- `src/bluetooth/qnx/ppshelpers.cpp:331`: `pps_decoder_get_bool`
- `src/bluetooth/qnx/ppshelpers.cpp:340`: `pps_decoder_get_int`
- `src/bluetooth/qnx/ppshelpers.cpp:351`: `pps_decoder_cleanup`
- `src/bluetooth/qnx/ppshelpers.cpp:371`: `pps_decoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:372`: `pps_decoder_initialize`
- `src/bluetooth/qnx/ppshelpers.cpp:373`: `pps_decoder_parse_pps_str`
- `src/bluetooth/qnx/ppshelpers.cpp:374`: `pps_decoder_push`
- `src/bluetooth/qnx/ppshelpers.cpp:377`: `pps_decoder_type`
- `src/bluetooth/qnx/ppshelpers.cpp:380`: `pps_decoder_get_string`
- `src/bluetooth/qnx/ppshelpers.cpp:384`: `pps_decoder_get_bool`
- `src/bluetooth/qnx/ppshelpers.cpp:390`: `pps_decoder_cleanup`
- `src/bluetooth/qnx/ppshelpers.cpp:395`: `pps_decoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:419`: `pps_decoder_parse_pps_str`
- `src/bluetooth/qnx/ppshelpers.cpp:421`: `pps_decoder_push`
- `src/bluetooth/qnx/ppshelpers.cpp:423`: `pps_decoder_get_string`
- `src/bluetooth/qnx/ppshelpers_p.h:113`: `pps_decoder_t`

### pps_encoder_* API (C-60)

Stele status: **not supported** (matrix: Not planned).

- `src/bluetooth/qnx/ppshelpers.cpp:122`: `pps_encoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:124`: `pps_encoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:125`: `pps_encoder_initialize`
- `src/bluetooth/qnx/ppshelpers.cpp:126`: `pps_encoder_add_string`
- `src/bluetooth/qnx/ppshelpers.cpp:128`: `pps_encoder_add_string`
- `src/bluetooth/qnx/ppshelpers.cpp:133`: `pps_encoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:135`: `pps_encoder_buffer`
- `src/bluetooth/qnx/ppshelpers.cpp:136`: `pps_encoder_buffer`
- `src/bluetooth/qnx/ppshelpers.cpp:137`: `pps_encoder_buffer`
- `src/bluetooth/qnx/ppshelpers.cpp:137`: `pps_encoder_length`
- `src/bluetooth/qnx/ppshelpers.cpp:145`: `pps_encoder_cleanup`
- `src/bluetooth/qnx/ppshelpers.cpp:151`: `pps_encoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:152`: `pps_encoder_start_object`
- `src/bluetooth/qnx/ppshelpers.cpp:153`: `pps_encoder_add_int`
- `src/bluetooth/qnx/ppshelpers.cpp:155`: `pps_encoder_add_int`
- `src/bluetooth/qnx/ppshelpers.cpp:157`: `pps_encoder_add_string`
- `src/bluetooth/qnx/ppshelpers.cpp:160`: `pps_encoder_add_string`
- `src/bluetooth/qnx/ppshelpers.cpp:163`: `pps_encoder_add_string`
- `src/bluetooth/qnx/ppshelpers.cpp:166`: `pps_encoder_end_object`
- `src/bluetooth/qnx/ppshelpers.cpp:166`: `pps_encoder_error_t`
- `src/bluetooth/qnx/ppshelpers.cpp:178`: `pps_encoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:179`: `pps_encoder_add_json`
- `src/bluetooth/qnx/ppshelpers.cpp:185`: `pps_encoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:290`: `pps_encoder_t`
- `src/bluetooth/qnx/ppshelpers.cpp:292`: `pps_encoder_start_object`
- `src/bluetooth/qnx/ppshelpers.cpp:293`: `pps_encoder_add_string`
- `src/bluetooth/qnx/ppshelpers.cpp:294`: `pps_encoder_start_array`
- `src/bluetooth/qnx/ppshelpers.cpp:295`: `pps_encoder_add_string`
- `src/bluetooth/qnx/ppshelpers.cpp:296`: `pps_encoder_end_array`
- `src/bluetooth/qnx/ppshelpers.cpp:297`: `pps_encoder_end_object`
- `src/bluetooth/qnx/ppshelpers_p.h:93`: `pps_encoder_t`
- `src/bluetooth/qnx/ppshelpers_p.h:95`: `pps_encoder_t`

### pps.h, libpps or -lpps dependency (C-60)

Stele status: **not supported** (matrix: Not planned).

- `src/bluetooth/qbluetoothlocaldevice_qnx.cpp:37`: `pps.h`
- `src/bluetooth/qbluetoothservicediscoveryagent_qnx.cpp:44`: `pps.h`
- `src/bluetooth/qnx/ppshelpers_p.h:50`: `pps.h`
