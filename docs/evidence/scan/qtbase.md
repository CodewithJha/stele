# PPS usage scan: qtbase

Static source scan only. It identifies PPS features in use; it does not show that an application builds or runs unchanged on Stele.

- Repository: <https://github.com/qt/qtbase>
- Commit: `e6f8b072d2bf15f8b82bede48ff29ce8ac8dbd9a`
- License: Qt Commercial OR LGPL-2.1 OR LGPL-3; LICENSE.LGPLv21, LICENSE.LGPLv3
- Files scanned: 9862; PPS-related files: 20
- Status source: `../../PPS-COMPAT.md`; heuristic matches are labelled below.
- Reports contain file paths, line numbers and matched tokens only; no third-party source is included.

## Totals

| Features found | Occurrences | Heuristic occurrences | Supported | Partial | Not supported | Unknown |
|---:|---:|---:|---:|---:|---:|---:|
| 9 | 211 | 35 | 4 | 2 | 3 | 0 |

## Features

| Scanner feature | Matrix row | Matrix status | Scanner status | Occurrences | Heuristic |
|---|---|---|---|---:|---:|
| PPS object path under /pps | [C-01](../../PPS-COMPAT.md) (Objects as files under a mount point) | Supported | supported | 11 | 0 |
| PPS @object read-format header | [C-05](../../PPS-COMPAT.md) (Read format) | Supported | supported | 5 | 5 |
| PPS attribute encoding (::, :c:, :b:, :n:, :b64:, :json:) | [C-06](../../PPS-COMPAT.md) (Encodings) | Partial | partial | 24 | 24 |
| Default non-blocking PPS access | [C-17](../../PPS-COMPAT.md) (Non-blocking by default) | Partial | partial | 3 | 3 |
| Switch blocking mode with fcntl or FIONBIO | [C-19](../../PPS-COMPAT.md) (Switch blocking mode later) | Supported | supported | 3 | 3 |
| Special object .all in full mode | [C-30](../../PPS-COMPAT.md) (`.all` in full mode) | Supported | supported | 1 | 0 |
| pps_decoder_* API | [C-60](../../PPS-COMPAT.md) (Encoding and decoding API (`pps_encoder_*`, `pps_decoder_*`)) | Not planned | not supported | 96 | 0 |
| pps_encoder_* API | [C-60](../../PPS-COMPAT.md) (Encoding and decoding API (`pps_encoder_*`, `pps_decoder_*`)) | Not planned | not supported | 55 | 0 |
| pps.h, libpps or -lpps dependency | [C-60](../../PPS-COMPAT.md) (Encoding and decoding API (`pps_encoder_*`, `pps_decoder_*`)) | Not planned | not supported | 13 | 0 |

## Occurrences

### PPS object path under /pps (C-01)

Stele status: **supported** (matrix: Supported).

- `src/corelib/kernel/qppsobject.cpp:67`: `/pps`
- `src/corelib/tools/qlocale_blackberry.cpp:50`: `/pps`
- `src/corelib/tools/qlocale_blackberry.cpp:51`: `/pps`
- `src/corelib/tools/qlocale_blackberry.cpp:52`: `/pps`
- `src/corelib/tools/qlocale_blackberry.cpp:53`: `/pps`
- `src/network/bearer/qnetworkconfiguration.cpp:206`: `/pps`
- `src/plugins/platforms/qnx/qqnxbuttoneventnotifier.cpp:52`: `/pps`
- `src/plugins/platforms/qnx/qqnxnavigatoreventnotifier.cpp:56`: `/pps`
- `src/plugins/platforms/qnx/qqnxnavigatorpps.cpp:45`: `/pps`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:59`: `/pps`
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:78`: `/pps`

### PPS @object read-format header (C-05)

Stele status: **supported** (matrix: Supported).

- `src/plugins/platforms/qnx/qqnxbuttoneventnotifier.cpp:189`: `@object`; heuristic
- `src/plugins/platforms/qnx/qqnxnavigatoreventnotifier.cpp:105`: `@object`; heuristic
- `src/plugins/platforms/qnx/qqnxnavigatorpps.cpp:145`: `@object`; heuristic
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:1729`: `@object`; heuristic
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:1745`: `@object`; heuristic

### PPS attribute encoding (::, :c:, :b:, :n:, :b64:, :json:) (C-06)

Stele status: **partial** (matrix: Partial).

- `src/corelib/kernel/qppsobject.cpp:111`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:159`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:186`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:192`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:198`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:212`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:275`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:289`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:316`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:364`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:381`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:444`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:450`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:681`: `::`; heuristic
- `src/corelib/kernel/qppsobject.cpp:692`: `::`; heuristic
- `src/corelib/kernel/qppsobjectprivate_p.h:102`: `::`; heuristic
- `src/corelib/kernel/qppsobjectprivate_p.h:112`: `::`; heuristic
- `src/plugins/platforms/qnx/qqnxnavigatoreventnotifier.cpp:148`: `::`; heuristic
- `src/plugins/platforms/qnx/qqnxnavigatoreventnotifier.cpp:150`: `::`; heuristic
- `src/plugins/platforms/qnx/qqnxnavigatoreventnotifier.cpp:153`: `::`; heuristic
- `src/plugins/platforms/qnx/qqnxnavigatorpps.cpp:91`: `::`; heuristic
- `src/plugins/platforms/qnx/qqnxnavigatorpps.cpp:94`: `::`; heuristic
- `src/plugins/platforms/qnx/qqnxwindow.cpp:656`: `::`; heuristic
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:205`: `::`; heuristic

### Default non-blocking PPS access (C-17)

Stele status: **partial** (matrix: Partial).

- `src/corelib/kernel/qppsobject.cpp:550`: `O_NONBLOCK`; heuristic
- `src/corelib/kernel/qppsobject.cpp:575`: `O_NONBLOCK`; heuristic
- `src/corelib/kernel/qppsobject.cpp:577`: `O_NONBLOCK`; heuristic

### Switch blocking mode with fcntl or FIONBIO (C-19)

Stele status: **supported** (matrix: Supported).

- `src/corelib/kernel/qppsobject.cpp:544`: `fcntl(`; heuristic
- `src/corelib/kernel/qppsobject.cpp:567`: `fcntl(`; heuristic
- `src/corelib/kernel/qppsobject.cpp:580`: `fcntl(`; heuristic

### Special object .all in full mode (C-30)

Stele status: **supported** (matrix: Supported).

- `src/corelib/kernel/qppsobject.cpp:67`: `.all`

### pps_decoder_* API (C-60)

Stele status: **not supported** (matrix: Not planned).

- `config.tests/unix/pps/pps.cpp:38`: `pps_decoder_t`
- `config.tests/unix/pps/pps.cpp:40`: `pps_decoder_initialize`
- `src/corelib/kernel/qppsobject.cpp:103`: `pps_decoder_t`
- `src/corelib/kernel/qppsobject.cpp:106`: `pps_decoder_error_t`
- `src/corelib/kernel/qppsobject.cpp:106`: `pps_decoder_initialize`
- `src/corelib/kernel/qppsobject.cpp:111`: `pps_decoder_initialize`
- `src/corelib/kernel/qppsobject.cpp:115`: `pps_decoder_cleanup`
- `src/corelib/kernel/qppsobject.cpp:133`: `pps_decoder_t`
- `src/corelib/kernel/qppsobject.cpp:135`: `pps_decoder_flags`
- `src/corelib/kernel/qppsobject.cpp:153`: `pps_decoder_t`
- `src/corelib/kernel/qppsobject.cpp:156`: `pps_decoder_error_t`
- `src/corelib/kernel/qppsobject.cpp:156`: `pps_decoder_get_string`
- `src/corelib/kernel/qppsobject.cpp:167`: `pps_decoder_t`
- `src/corelib/kernel/qppsobject.cpp:177`: `pps_decoder_is_integer`
- `src/corelib/kernel/qppsobject.cpp:178`: `pps_decoder_error_t`
- `src/corelib/kernel/qppsobject.cpp:178`: `pps_decoder_get_int`
- `src/corelib/kernel/qppsobject.cpp:184`: `pps_decoder_get_int64`
- `src/corelib/kernel/qppsobject.cpp:192`: `pps_decoder_get_int`
- `src/corelib/kernel/qppsobject.cpp:196`: `pps_decoder_error_t`
- `src/corelib/kernel/qppsobject.cpp:196`: `pps_decoder_get_double`
- `src/corelib/kernel/qppsobject.cpp:198`: `pps_decoder_get_double`
- `src/corelib/kernel/qppsobject.cpp:206`: `pps_decoder_t`
- `src/corelib/kernel/qppsobject.cpp:209`: `pps_decoder_error_t`
- `src/corelib/kernel/qppsobject.cpp:209`: `pps_decoder_get_bool`
- `src/corelib/kernel/qppsobject.cpp:212`: `pps_decoder_get_bool`
- `src/corelib/kernel/qppsobject.cpp:221`: `pps_decoder_t`
- `src/corelib/kernel/qppsobject.cpp:222`: `pps_decoder_t`
- `src/corelib/kernel/qppsobject.cpp:246`: `pps_decoder_t`
- `src/corelib/kernel/qppsobject.cpp:248`: `pps_decoder_type`
- `src/corelib/kernel/qppsobject.cpp:280`: `pps_decoder_t`
- `src/corelib/kernel/qppsobject.cpp:284`: `pps_decoder_length`
- `src/corelib/kernel/qppsobject.cpp:287`: `pps_decoder_error_t`
- `src/corelib/kernel/qppsobject.cpp:287`: `pps_decoder_goto_index`
- `src/corelib/kernel/qppsobject.cpp:289`: `pps_decoder_goto_index`
- `src/corelib/kernel/qppsobject.cpp:307`: `pps_decoder_t`
- `src/corelib/kernel/qppsobject.cpp:311`: `pps_decoder_length`
- `src/corelib/kernel/qppsobject.cpp:314`: `pps_decoder_error_t`
- `src/corelib/kernel/qppsobject.cpp:314`: `pps_decoder_goto_index`
- `src/corelib/kernel/qppsobject.cpp:316`: `pps_decoder_goto_index`
- `src/corelib/kernel/qppsobject.cpp:320`: `pps_decoder_name`
- `src/corelib/kernel/qppsobjectprivate_p.h:76`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:77`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:78`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:79`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:80`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:81`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:82`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:83`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:84`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:87`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:88`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:98`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:100`: `pps_decoder_error_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:100`: `pps_decoder_push`
- `src/corelib/kernel/qppsobjectprivate_p.h:102`: `pps_decoder_push`
- `src/corelib/kernel/qppsobjectprivate_p.h:108`: `pps_decoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:110`: `pps_decoder_error_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:110`: `pps_decoder_pop`
- `src/corelib/kernel/qppsobjectprivate_p.h:112`: `pps_decoder_pop`
- `src/corelib/tools/qlocale_blackberry.cpp:210`: `pps_decoder_t`
- `src/corelib/tools/qlocale_blackberry.cpp:211`: `pps_decoder_initialize`
- `src/corelib/tools/qlocale_blackberry.cpp:212`: `pps_decoder_parse_pps_str`
- `src/corelib/tools/qlocale_blackberry.cpp:213`: `pps_decoder_push`
- `src/corelib/tools/qlocale_blackberry.cpp:215`: `pps_decoder_get_string`
- `src/corelib/tools/qlocale_blackberry.cpp:219`: `pps_decoder_get_int`
- `src/corelib/tools/qlocale_blackberry.cpp:224`: `pps_decoder_cleanup`
- `src/network/bearer/qnetworkconfiguration.cpp:223`: `pps_decoder_t`
- `src/network/bearer/qnetworkconfiguration.cpp:224`: `pps_decoder_initialize`
- `src/network/bearer/qnetworkconfiguration.cpp:229`: `pps_decoder_error_t`
- `src/network/bearer/qnetworkconfiguration.cpp:230`: `pps_decoder_push`
- `src/network/bearer/qnetworkconfiguration.cpp:231`: `pps_decoder_push`
- `src/network/bearer/qnetworkconfiguration.cpp:232`: `pps_decoder_cleanup`
- `src/network/bearer/qnetworkconfiguration.cpp:236`: `pps_decoder_is_integer`
- `src/network/bearer/qnetworkconfiguration.cpp:238`: `pps_decoder_cleanup`
- `src/network/bearer/qnetworkconfiguration.cpp:243`: `pps_decoder_get_int`
- `src/network/bearer/qnetworkconfiguration.cpp:246`: `pps_decoder_cleanup`
- `src/network/bearer/qnetworkconfiguration.cpp:270`: `pps_decoder_cleanup`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:94`: `pps_decoder_cleanup`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:114`: `pps_decoder_t`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:117`: `pps_decoder_initialize`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:180`: `pps_decoder_parse_pps_str`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:181`: `pps_decoder_push`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:183`: `pps_decoder_dump_tree`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:187`: `pps_decoder_get_string`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:192`: `pps_decoder_get_string`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:203`: `pps_decoder_get_string`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:217`: `pps_decoder_push`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:221`: `pps_decoder_get_int`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.h:79`: `pps_decoder_t`
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:97`: `pps_decoder_t`
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:98`: `pps_decoder_initialize`
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:99`: `pps_decoder_parse_pps_str`
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:100`: `pps_decoder_push`
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:102`: `pps_decoder_get_string`
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:106`: `pps_decoder_get_int`
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:111`: `pps_decoder_cleanup`

### pps_encoder_* API (C-60)

Stele status: **not supported** (matrix: Not planned).

- `src/corelib/kernel/qppsobject.cpp:371`: `pps_encoder_t`
- `src/corelib/kernel/qppsobject.cpp:372`: `pps_encoder_initialize`
- `src/corelib/kernel/qppsobject.cpp:379`: `pps_encoder_buffer`
- `src/corelib/kernel/qppsobject.cpp:381`: `pps_encoder_buffer`
- `src/corelib/kernel/qppsobject.cpp:386`: `pps_encoder_cleanup`
- `src/corelib/kernel/qppsobject.cpp:390`: `pps_encoder_t`
- `src/corelib/kernel/qppsobject.cpp:394`: `pps_encoder_error_t`
- `src/corelib/kernel/qppsobject.cpp:397`: `pps_encoder_add_bool`
- `src/corelib/kernel/qppsobject.cpp:398`: `pps_encoder_add_bool`
- `src/corelib/kernel/qppsobject.cpp:406`: `pps_encoder_add_double`
- `src/corelib/kernel/qppsobject.cpp:407`: `pps_encoder_add_double`
- `src/corelib/kernel/qppsobject.cpp:410`: `pps_encoder_add_int`
- `src/corelib/kernel/qppsobject.cpp:411`: `pps_encoder_add_int`
- `src/corelib/kernel/qppsobject.cpp:414`: `pps_encoder_add_int64`
- `src/corelib/kernel/qppsobject.cpp:415`: `pps_encoder_add_int64`
- `src/corelib/kernel/qppsobject.cpp:418`: `pps_encoder_add_string`
- `src/corelib/kernel/qppsobject.cpp:419`: `pps_encoder_add_string`
- `src/corelib/kernel/qppsobject.cpp:422`: `pps_encoder_start_array`
- `src/corelib/kernel/qppsobject.cpp:423`: `pps_encoder_start_array`
- `src/corelib/kernel/qppsobject.cpp:426`: `pps_encoder_end_array`
- `src/corelib/kernel/qppsobject.cpp:427`: `pps_encoder_end_array`
- `src/corelib/kernel/qppsobject.cpp:431`: `pps_encoder_start_object`
- `src/corelib/kernel/qppsobject.cpp:432`: `pps_encoder_start_object`
- `src/corelib/kernel/qppsobject.cpp:435`: `pps_encoder_end_object`
- `src/corelib/kernel/qppsobject.cpp:436`: `pps_encoder_end_object`
- `src/corelib/kernel/qppsobject.cpp:440`: `pps_encoder_add_null`
- `src/corelib/kernel/qppsobject.cpp:441`: `pps_encoder_add_null`
- `src/corelib/kernel/qppsobject.cpp:457`: `pps_encoder_t`
- `src/corelib/kernel/qppsobject.cpp:468`: `pps_encoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:90`: `pps_encoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:92`: `pps_encoder_t`
- `src/corelib/kernel/qppsobjectprivate_p.h:93`: `pps_encoder_t`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:100`: `pps_encoder_cleanup`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:113`: `pps_encoder_t`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:116`: `pps_encoder_initialize`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:151`: `pps_encoder_add_string`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:152`: `pps_encoder_add_string`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:244`: `pps_encoder_reset`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:247`: `pps_encoder_add_string`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:259`: `pps_encoder_add_string`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:269`: `pps_encoder_reset`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:275`: `pps_encoder_buffer`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:275`: `pps_encoder_length`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:288`: `pps_encoder_add_string`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:289`: `pps_encoder_start_object`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:291`: `pps_encoder_add_string`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:292`: `pps_encoder_add_string`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:294`: `pps_encoder_end_object`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.h:78`: `pps_encoder_t`
- `src/plugins/platforms/qnx/qqnxwindow.cpp:644`: `pps_encoder_t`
- `src/plugins/platforms/qnx/qqnxwindow.cpp:646`: `pps_encoder_initialize`
- `src/plugins/platforms/qnx/qqnxwindow.cpp:647`: `pps_encoder_add_string`
- `src/plugins/platforms/qnx/qqnxwindow.cpp:649`: `pps_encoder_buffer`
- `src/plugins/platforms/qnx/qqnxwindow.cpp:650`: `pps_encoder_length`
- `src/plugins/platforms/qnx/qqnxwindow.cpp:654`: `pps_encoder_cleanup`

### pps.h, libpps or -lpps dependency (C-60)

Stele status: **not supported** (matrix: Not planned).

- `config.tests/unix/pps/pps.cpp:34`: `pps.h`
- `config.tests/unix/pps/pps.pro:3`: `-lpps`
- `src/corelib/kernel/kernel.pri:187`: `-lpps`
- `src/corelib/kernel/qppsobject.cpp:51`: `pps.h`
- `src/corelib/kernel/qppsobjectprivate_p.h:53`: `pps.h`
- `src/corelib/tools/qlocale_blackberry.cpp:43`: `pps.h`
- `src/network/bearer/qnetworkconfiguration.cpp:40`: `pps.h`
- `src/plugins/platforms/qnx/qnx.pro:136`: `-lpps`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.cpp:46`: `pps.h`
- `src/plugins/platforms/qnx/qqnxvirtualkeyboardpps.h:39`: `pps.h`
- `src/plugins/platforms/qnx/qqnxwindow.cpp:52`: `pps.h`
- `tests/auto/corelib/tools/qlocale/test/test.pro:20`: `-lpps`
- `tests/auto/corelib/tools/qlocale/tst_qlocale.cpp:76`: `pps.h`
