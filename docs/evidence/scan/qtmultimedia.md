# PPS usage scan: qtmultimedia

Static source scan only. It identifies PPS features in use; it does not show that an application builds or runs unchanged on Stele.

- Repository: <https://github.com/qt/qtmultimedia>
- Commit: `4dd780a81e886a8a5eb86d1a045716ac4194eba1`
- License: Qt Commercial OR LGPL-2.1 OR LGPL-3; LICENSE.LGPLv21, LICENSE.LGPLv3
- Files scanned: 1491; PPS-related files: 3
- Status source: `../../PPS-COMPAT.md`; heuristic matches are labelled below.
- Reports contain file paths, line numbers and matched tokens only; no third-party source is included.

## Totals

| Features found | Occurrences | Heuristic occurrences | Supported | Partial | Not supported | Unknown |
|---:|---:|---:|---:|---:|---:|---:|
| 3 | 13 | 0 | 1 | 0 | 2 | 0 |

## Features

| Scanner feature | Matrix row | Matrix status | Scanner status | Occurrences | Heuristic |
|---|---|---|---|---:|---:|
| PPS object path under /pps | [C-01](../../PPS-COMPAT.md) (Objects as files under a mount point) | Supported | supported | 2 | 0 |
| pps_decoder_* API | [C-60](../../PPS-COMPAT.md) (Encoding and decoding API (`pps_encoder_*`, `pps_decoder_*`)) | Not planned | not supported | 9 | 0 |
| pps.h, libpps or -lpps dependency | [C-60](../../PPS-COMPAT.md) (Encoding and decoding API (`pps_encoder_*`, `pps_decoder_*`)) | Not planned | not supported | 2 | 0 |

## Occurrences

### PPS object path under /pps (C-01)

Stele status: **supported** (matrix: Supported).

- `src/plugins/qnx/mediaplayer/mmrenderermetadata.cpp:70`: `/pps`
- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:64`: `/pps`

### pps_decoder_* API (C-60)

Stele status: **not supported** (matrix: Not planned).

- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:154`: `pps_decoder_t`
- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:156`: `pps_decoder_initialize`
- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:159`: `pps_decoder_cleanup`
- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:163`: `pps_decoder_push`
- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:167`: `pps_decoder_get_string`
- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:170`: `pps_decoder_get_string`
- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:173`: `pps_decoder_get_string`
- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:180`: `pps_decoder_get_string`
- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:191`: `pps_decoder_cleanup`

### pps.h, libpps or -lpps dependency (C-60)

Stele status: **not supported** (matrix: Not planned).

- `src/plugins/qnx/mediaplayer/mediaplayer.pri:30`: `-lpps`
- `src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp:42`: `pps.h`
