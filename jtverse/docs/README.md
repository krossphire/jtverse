<!-- jtverse:start -->
# JTverse 0.1.0-alpha16 (Unofficial Multi-QSO Fork of WSJT-Z)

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
1. Download `JTverse-0.1.0-alpha16-win64.zip` from the [JTverse releases](https://github.com/krossphire/jtverse/releases).
2. Check its SHA-256 against the `SHA256SUMS` file from the same release. In Windows PowerShell, run `Get-FileHash .\JTverse-0.1.0-alpha16-win64.zip -Algorithm SHA256`.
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
In MSYS2 UCRT64, configure with CMake and Ninja using `-DCMAKE_BUILD_TYPE=Release -DOMNIJT_RX_ONLY=OFF`, plus the Hamlib 4.7.2 and UCRT64 paths. The complete recipe is in [.github/workflows/jtverse-release.yml](https://github.com/krossphire/jtverse/blob/HEAD/.github/workflows/jtverse-release.yml). GitHub Actions runs it when a `v*` tag is pushed and creates only a draft release, which the maintainer reviews before publishing. OmniRig support is off by default (`WSJT_ENABLE_OMNIRIG=OFF`); configure with `-DWSJT_ENABLE_OMNIRIG=ON` on a machine that has OmniRig installed to build it.

## License and source
JTverse is free software under the GNU General Public License v3 (see [COPYING](COPYING)). It's based on WSJT-X by Joe Taylor K1JT, Steve Franke K9AN, Bill Somerville G4WJS and the WSJT Development Group, and on WSJT-Z by SQ9FVE and contributors. Complete corresponding source is at https://github.com/krossphire/jtverse, at the tag named for each release (`v0.1.0-alpha16` for this version). You may redistribute and modify JTverse under the terms of GPL-3, keeping the original copyright notices.

---
<!-- jtverse:end -->
