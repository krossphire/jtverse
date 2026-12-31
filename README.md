<!-- jtverse:start -->
# JTverse 0.1.0-alpha14 (Unofficial Multi-QSO Fork of WSJT-Z)

> ⚠️ **BETA TEST BUILD. EXPERIMENTAL MULTI-SIGNAL TRANSMIT SOFTWARE. READ ALL OF THIS BEFORE YOU KEY UP.**

**JTverse** is an unofficial, GPL-3.0 fork of [WSJT-Z](https://github.com/sq9fve/wsjt-z) (v2.0.24, based on [WSJT-X](https://wsjt.sourceforge.io/wsjtx.html) 3.0.0). It runs up to 3 simultaneous FT8/FT4 QSOs per T/R period by summing up to 3 TX audio streams, inside the familiar WSJT-Z interface. Maintainer: K5PO.

The Windows release builds are **multi-stream TX capable**, compiled in Release mode with `OMNIJT_RX_ONLY=OFF`. Transmission and PTT are available when you enable them. A developer can still make a receive-only build with `-DOMNIJT_RX_ONLY=ON`, which disables TX and PTT at compile time.

- **License:** GNU General Public License v3.0 ([COPYING](COPYING)).
- **Attribution:** Credits to **Joe Taylor, K1JT**, Steve Franke, K9AN, Bill Somerville, G4WJS, and the **WSJT Development Group** (WSJT-X), and **SQ9FVE and contributors** (WSJT-Z). See [NOTICE.md](NOTICE.md).
- **Disclaimer:** JTverse is unofficial and is not affiliated with or endorsed by the WSJT-X Development Group or SQ9FVE / WSJT-Z.

## Warnings: read first
1. **You are the control operator.** You are responsible for your signal under FCC Part 97, or your country's rules. Multi-stream TX puts 2 or 3 FT8/FT4 signals on the air at once from one transmitter.
2. **Linearity matters.** Summed streams are a multi-tone signal. Any non-linear stage (overdriven exciter, ALC action, compressed or class-C amplifier) creates intermodulation products that can QRM other operators. Run your chain linear: moderate drive, no ALC, no audio clipping. Use predistortion (e.g. Flex APD) if you have it. If you can, check your signal on a remote receiver such as a KiwiSDR or WebSDR.
3. **Composite level is fixed.** The software holds the summed peak at or below a single stock signal and splits it evenly (−6.02 dB per stream at Max QSOs 2, −9.54 dB at 3). A peak-reading wattmeter will jump when the stream count changes. That's expected; it is not a level increase.
4. **Start at Max QSOs 2.** Use 3 only once you've confirmed 2 is clean on your station.
5. **Standard frequencies only.** JTverse stays on the normal FT8/FT4 sub-bands and places its streams in one tight cluster in a clear spot. Don't use it for DXpedition Fox/Hound or SuperFox operation.
6. **Alpha-quality code.** It can mis-sequence, miss logging, or crash. Watch it while it runs, check your log afterward, and back up your existing logs first.
7. **Separate settings.** On first run JTverse copies your WSJT-X/WSJT-Z settings into its own folder (`%LOCALAPPDATA%\JTverse`) and never modifies the originals. Max QSOs 1 behaves like stock WSJT-Z.
8. **No warranty.** This program is provided under GPL-3 WITHOUT ANY WARRANTY. See `COPYING`.

## Install
1. Download `JTverse-0.1.0-alpha14-win64.zip` from the [JTverse releases](https://github.com/krossphire/jtverse/releases).
2. Check its SHA-256 against the `SHA256SUMS` file from the same release. In Windows PowerShell, run `Get-FileHash .\JTverse-0.1.0-alpha14-win64.zip -Algorithm SHA256`.
3. Unzip it anywhere and run `bin\JTverse.exe`. Windows 64-bit only.

## Settings import
JTverse keeps its own settings in `JTverse.ini` under `%LOCALAPPDATA%\JTverse` and never writes to the WSJT-X / WSJT-Z settings. In this TX-capable build, the first launch, the first launch of a new version, and **File > Re-import settings from WSJT-X/WSJT-Z...** copy the upstream settings into JTverse, including the rig, PTT, transmit audio, logging, and spotting settings. Existing JTverse settings are backed up first, and JTverse-specific settings are kept. Check your radio and audio settings before enabling transmission.

All JTverse-specific settings are on the **JTverse** settings tab.

## What's new in alpha14
- **Dial change on the same band and mode:** shows a red "Dial moved N Hz, slots kept" warning. It no longer clears your QSOs. A band or mode change still clears them.
- **Wrap Up button:** stops taking new QSOs, drops stations that never answered, finishes the ones in progress, then turns off Enable Tx.
- **"Answer stations calling me" option** (JTverse settings tab, on by default): stations calling you directly get a slot ahead of unanswered calls. It never outranks a needed new DXCC and respects your dupe window and WSJT-Z filters.
- **Late replies:** a reply that decodes in time now goes out in the same period instead of costing an extra cycle.
- **Max QSOs:** lowering to 1 mid-QSO now returns to the stock layout and stock level as soon as that QSO finishes.
- **Header:** the Multi-QSO count updates immediately.

## Reporting issues
Send K5PO the UTC time and a screenshot, plus `ALL.TXT` and the `diag\` folder from `%LOCALAPPDATA%\JTverse`.

## Building Windows packages
In MSYS2 UCRT64, configure with CMake and Ninja using `-DCMAKE_BUILD_TYPE=Release -DOMNIJT_RX_ONLY=OFF`, plus the Hamlib 4.7.2 and UCRT64 paths. The complete recipe is in [.github/workflows/windows-release.yml](https://github.com/krossphire/jtverse/blob/HEAD/.github/workflows/windows-release.yml). GitHub Actions runs it when a `v*` tag is pushed and creates only a draft release, which the maintainer reviews before publishing. OmniRig support is off by default (`WSJT_ENABLE_OMNIRIG=OFF`); configure with `-DWSJT_ENABLE_OMNIRIG=ON` on a machine that has OmniRig installed to build it.

## License and source
JTverse is free software under the GNU General Public License v3 (see [COPYING](COPYING)). It's based on WSJT-X by Joe Taylor K1JT, Steve Franke K9AN, Bill Somerville G4WJS and the WSJT Development Group, and on WSJT-Z by SQ9FVE and contributors. Complete corresponding source is at https://github.com/krossphire/jtverse, at the tag named for each release (`v0.1.0-alpha14` for this version). You may redistribute and modify JTverse under the terms of GPL-3, keeping the original copyright notices.

---
<!-- jtverse:end -->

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
- **SQ9FVE and contributors** — for [WSJT-Z](https://github.com/sq9fve/wsjt-z), on which JTverse is based
- **JTDX team** — for the multi-threaded FT8 decoder enhancements that informed the WSJT-Z decoder pipeline
- **JTSDK** — for the Windows build environment
- **WSJT-Z contributors** — see the commit log
