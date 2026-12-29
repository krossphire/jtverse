# Omni-JT (Unofficial Multi-QSO Fork of WSJT-Z)

**Omni-JT** is an unofficial, GPL-3.0 fork of [WSJT-Z](https://github.com/sq9fve/wsjt-z) (v2.0.23, based on [WSJT-X](https://wsjt.sourceforge.io/wsjtx.html) 3.0.0) adding multi-QSO FT8/FT4 capability while preserving WSJT-Z's familiar workflow.

- **License:** GNU General Public License v3.0 (COPYING).
- **Attribution:** Credits to **Joe Taylor, K1JT** and the **WSJT Development Group** (WSJT-X), and **SQ9FVE** (WSJT-Z). See NOTICE.md.
- **Disclaimer:** Omni-JT is unofficial and is not affiliated with or endorsed by the WSJT-X Development Group or SQ9FVE / WSJT-Z.
- **Safety:** Early alpha builds are compiled with OMNIJT_RX_ONLY=1, which hard-disables all TX and PTT paths at compile time.

---

## Omni-JT 0.1.0-alpha1 test build: settings import and station safety overrides

Omni-JT keeps its own settings in its own folder (Omni-JT.ini under the Omni-JT application data folder) and never writes to the WSJT-X / WSJT-Z settings or log.

On first launch (if Omni-JT.ini does not exist yet), and whenever you use **File > Re-import settings from WSJT-X/WSJT-Z...**, Omni-JT copies the upstream .ini read-only into Omni-JT.ini. Right after that copy, these **test-build safety overrides** are applied to Omni-JT.ini only:

| Setting (ini key, [Configuration]) | Imported from WSJT-Z | Omni-JT test build |
|---|---|---|
| Rig (Rig) | e.g. FlexRadio 6xxx | None (no CAT connection to SmartSDR CAT on 127.0.0.1:60000, no retuning, no Fake It split) |
| PTT Method (PTTMethod) | e.g. CAT | VOX (never CAT / RTS / DTR) |
| Audio input (SoundInName) | e.g. DAX RX 1 (FlexRadio DAX) | unchanged |
| Audio output (SoundOutName) | e.g. DAX TX (FlexRadio DAX) | cleared if the name contains both "DAX" and "TX" (case-insensitive); otherwise unchanged. Windows volume and mute settings are never touched. |
| UDP Server (UDPServer) | e.g. 224.0.0.1 | 127.0.0.1 |
| UDP Server Port (UDPServerPort) | e.g. 2237 | 2238 |
| Auto Log (AutoLog) | e.g. true | false |
| PSK Reporter spotting (PSKReporter) | e.g. true | false |
| Log | wsjtx_log.adi | read-only copy in the Omni-JT data folder, used for worked-before only |

Saved alternate configurations under [MultiSettings/<name>] get the same overrides. The import dialog shows "Test-build safety overrides applied" with the list of changes, and the same is logged.

This build is compiled with OMNIJT_RX_ONLY=ON: all TX and PTT paths are disabled at compile time.

OmniRig support is off by default (WSJT_ENABLE_OMNIRIG=OFF); configure with -DWSJT_ENABLE_OMNIRIG=ON on a machine that has OmniRig installed to build it.

<p align="center">
  <img src="docs/wsjtz_icon.png" alt="WSJT-Z" width="160">
</p>

<h1 align="center">WSJT-Z</h1>

<p align="center">
  A modified WSJT-X with extended automation, advanced filtering, and an enhanced decoder pipeline.
</p>

<p align="center">
  <a href="https://github.com/sq9fve/wsjt-z/releases"><img src="https://img.shields.io/github/v/release/sq9fve/wsjt-z?include_prereleases&label=release" alt="Latest release"></a>
  <a href="https://www.gnu.org/licenses/gpl-3.0.txt"><img src="https://img.shields.io/badge/license-GPL--3.0-blue" alt="License: GPL-3.0"></a>
  <a href="https://groups.io/g/WSJT-Z/topics"><img src="https://img.shields.io/badge/discuss-groups.io-orange" alt="groups.io"></a>
</p>

---

WSJT-Z is a fork of [WSJT-X](https://wsjt.sourceforge.io/wsjtx.html) by **Joe Taylor K1JT** and the WSJT Development Group. Initially developed as an automation project, WSJT-Z now focuses on extending the operating workflow with deeper filtering, smarter automation, and a more responsive UI — while keeping full compatibility with the upstream WSJT-X protocols.

WSJT-Z supports **FT8**, **FT4**, **FT2**, **JT4 / JT9 / JT65**, **Q65**, **MSK144**, **WSPR**, **Echo** and **FreqCal**.

> ⚠️ **Always monitor your transceiver while using WSJT-Z**, unless unattended/automated operation is explicitly permitted by the regulations in your country.

---

## Discussion & support

- **Groups.io (questions, comments, bug reports):** https://groups.io/g/WSJT-Z/topics
- **Issue tracker:** https://github.com/sq9fve/wsjt-z/issues
- **Changelog:** see [`changelog.txt`](changelog.txt) and the GitHub [Releases](https://github.com/sq9fve/wsjt-z/releases) page

## Download

Pre-built Windows installers and release notes are published on the GitHub **Releases** page:

  → **https://github.com/sq9fve/wsjt-z/releases**

## Features

### Operating workflow
- **Auto CQ** — call CQ unattended with configurable repeat count and band-rotation rules
- **Auto Call** — automatically respond to filtered stations until a daily/QSO limit is reached
- **AutoRx monitoring phase** — insert a receive-only window (configurable cycle count) into the Auto CQ / Auto Call rotation; transmit is disabled while monitoring
- **Pounce mode** — lock onto a specific call until the QSO completes
- **Priority call queue** — promote callsigns of interest to the front of the call list
- **PSK-priority Auto Call** — optionally prefer stations already heard by PSK Reporter receivers on your band
- **Auto Call Next** — chain QSOs without operator intervention
- **Rapid RR73 short QSO** — double-click TX2 to skip to an RR73 reply for a no-report exchange
- **Band-hopper** — schedule automatic band changes by time-of-day or activity

### Filtering & highlighting
- **Ignored stations list** — silence specific calls or prefixes, with one-click save of the current list into the permanent list
- **Prefix / state / continent / CQ-target filters** — include or exclude by call prefix, US state, continent, or directed-CQ target
- **DXCC / Continent / CQ Zone / ITU Zone** worked-before alerts (per-band variants supported)
- **New on band / new in mode / new for the year** highlighting
- **LoTW user filter** — restrict to stations active on Logbook of the World
- **Signal-strength threshold** filter

### Decoder pipeline
- **Multi-threaded FT8 decoder** (selectable: Auto, 1–12 threads) — substantial speed-ups on multi-core systems
- **JTDX-derived FT8 enhancements** — additional decoding passes, OSD on `ndepth=2`, lowered sync thresholds for weak signals
- **Early-decode dedup** — eliminates duplicate decodes within a single FT8 cycle in multi-threaded mode
- **Stacked-call DXpedition support** — parses composite `RR73;` messages and replies to the tertiary caller
- **Performance work in the C++ hot path** — cached filter lists, reduced regex compilation, gated debug logging, tuned Fortran release flags

### Integration & UX
- **QRZ.com lookup panel** — name, address, grid, biography
- **DX Station Map** — world-map window plotting stations calling you and your logged QSOs
- **Log rotation** — archive `wsjtx_log.adi` with a timestamped name from the File menu, or remotely via a UDP `RotateLog` message
- **Audio alerts** — configurable per-event sounds
- **PSK Reporter integration** — spotting plus band-activity feedback highlighting, fed by the documented `retrieve.pskreporter.info` query API
- **UDP control server** — optional inbound UDP `Configure` requests (mode/frequency/DX call, Auto-CQ/Auto-Call) for companion apps. Disabled by default; enabling it (**Accept UDP requests**) opens an unauthenticated control surface on all interfaces that can key your transmitter, so only enable it on a trusted network
- **Larger Band Activity window** with improved column layout
- **Custom alert rules**
- **NA_VHF / EU_VHF contest flows** with associated UI tweaks
- **Modernized highlighting model** with per-band overrides

## Tools

The `tools/` directory contains helper scripts for project maintenance:

- `tools/rebuild_usstate_db.py` — rebuilds `USState.db` (callsign → US state mapping used for state filtering) from the weekly FCC ULS amateur licensee dump. Stdlib-only Python; run with `--help` for options.

## License

Licensed under the **GNU General Public License v3** — see [`COPYING`](COPYING) and https://www.gnu.org/licenses/gpl-3.0.txt.

The vast majority of the code is created and copyrighted by the WSJT Development Group, led by Joe Taylor K1JT, and licensed under the same terms. WSJT-Z extensions follow the same license.

## Credits

- **WSJT Development Group** — Joe Taylor K1JT and contributors — for WSJT-X, the upstream project this fork is built on
- **JTDX team** — for the multi-threaded FT8 decoder enhancements that informed the WSJT-Z decoder pipeline
- **JTSDK** — for the Windows build environment
- **WSJT-Z contributors** — see the commit log
