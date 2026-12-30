# Security audit: WSJT-Z v2.0.23 and JTverse 0.1.0-alpha14

Audit date: 2026-12-30 (UTC)
Auditor environment: Linux cloud VM, read-only review of source and published Windows assets.
Scope requested: confirm, with evidence, that there is no virus, trojan, backdoor, or other malicious code in:

- (A) the latest upstream WSJT-Z release
- (B) JTverse branch `alpha14` at `77fcce0`, including `JTverse-0.1.0-alpha14-win64.zip`

This report does not change application code. No pull request was opened.

## Verdicts

| Target | Verdict | Malware found? |
|---|---|---|
| WSJT-Z latest (`v2.0.23`, commit `250aadec`) | **concerns** | No |
| JTverse `alpha14` (`77fcce0`) and published zip | **concerns** | No |

**No virus, trojan, backdoor, dropper, or other malicious implant was found** in the reviewed source trees or in the published Windows assets. ClamAV reported zero infections. Signature-base YARA reported zero matches. Community YARA hits were generic PE classifiers or well-known false positives, including hits that also fire on official MSYS2 Qt/libiconv DLLs.

The **concerns** verdict is for residual security issues that are real but are not malware: unsigned Windows binaries, a user-triggered Hamlib DLL download that replaces a loaded library with no hash or signature check, optional unauthenticated UDP control, user-configured alert command execution, QRZ credentials stored in the INI, and (for JTverse) incomplete proof that the published zip was built from tag `v0.1.0-alpha14`.

## 1. What was checked

### 1.1 Latest upstream WSJT-Z

GitHub API on 2026-12-30:

- Latest release: **WSJT-Z 2.0.23**, tag `v2.0.23`, published 2026-12-21T16:13:24Z, not a prerelease.
- Tag `v2.0.23` is a lightweight tag pointing at commit `250aadecd611a09c715adee6e84a4d23e6ad85e6`.
- `master` HEAD is the same commit. `compare/250aadec...master` is identical (`ahead_by: 0`).
- Nothing newer than v2.0.23 exists on the releases page.
- Assets:
  - `wsjtz-3.0.0-2.0.23-win64.exe` SHA-256 `1dfe5fccb539a861dffcd85776284863db13662103ba5647af9e295ee0fd8910` (matches GitHub digest)
  - `wsjtz-3.0.0-2.0.23-win32.exe` SHA-256 `470caa2cba8007bcf136312aa5b2c3c555cdd33ca13b3997f12b67b1c2f908eb` (matches GitHub digest)

JTverse’s stated base (`v2.0.23` / `250aadec`) is still the latest upstream release.

### 1.2 JTverse alpha14

- Local and `origin/alpha14` are both `77fcce0b31857858dc64a1d83379d98f1cb3930e`.
- Tag `v0.1.0-alpha14` points at that commit.
- Release asset `JTverse-0.1.0-alpha14-win64.zip` SHA-256 `8bfadf94c14b6269a55fe36955c57b19dd438f9c739e56cc8e736716f18ce03a` matches the requested hash and the GitHub digest.
- Size 64,985,523 bytes. Pre-release published 2026-12-30T21:41:15Z.

### 1.3 Pristine WSJT-X 3.0.0 source

Requested source: official tarball from SourceForge / `wsjt.sourceforge.io`.

What is actually published:

- `https://wsjt.sourceforge.io/wsjtx.html` now redirects readers to `https://wsjtx.github.io/wsjtx/`.
- The official downloads page says installers and source are published on GitHub, and that GitHub is the official source.
- SourceForge folder `wsjtx-3.0.0` contains **binaries and notes only**. There is no `wsjtx-3.0.0.tgz`, no `wsjtx-3.0.0-src.tar.gz`, and no `hashes.sha256` / `SHA256SUMS`. Direct requests for those names returned HTTP 404.
- SourceForge RSS does publish MD5s for the 3.0.0 **binaries** (not used as the source baseline):
  - `wsjtx-3.0.0-win64.exe` MD5 `d2bcbb784749c9b749ead6c8fa3897d7`
  - `wsjtx-3.0.0-win32.exe` MD5 `edc144169cc7f67c12eb04e6798024de`
  - `wsjtx_3.0.0_amd64.deb` MD5 `bb13e2c0dbb64a1b10915737ab457378`
- GitHub `WSJTX/wsjtx` tag `v3.0.0` is commit `ab976b1b4b72a96aaa3259591f68ad772af7d7f9`. The v3.0.0 GitHub release has no `*-src.tar.gz` asset (3.0.2 does).
- GitHub source archive `https://github.com/WSJTX/wsjtx/archive/refs/tags/v3.0.0.tar.gz`:
  - SHA-256 `eb8b72941b574f1ad16aa0b50ae8b0cc7eaa2943f9b7d4797ff910bf518042a7`
  - MD5 `a4b065986437e005b3f2987018c0919a`
  - No independently published checksum was found for this archive. GitHub-generated archives are not guaranteed to be byte-stable over time. The tree comparison used a clone of tag `v3.0.0` at the commit above.

WSJT-Z `Versions.cmake` still declares WSJT-X 3.0.0 (`WSJTX_VERSION_MAJOR/MINOR/PATCH` = 3.0.0, `WSJTX_VERSION_IS_RELEASE` = 1).

## 2. Source provenance diffs

Line endings differ widely (WSJT-Z vs WSJT-X: 1307 files differ only by CRLF). Comparisons below ignore CR/LF so the remaining differences are content changes.

### 2.1 WSJT-Z `250aadec` vs WSJT-X 3.0.0 `ab976b1`

| Class | Count |
|---|---|
| Files only in WSJT-X 3.0.0 | 148 |
| Files only in WSJT-Z | 34 |
| Content differences after LF normalization | 290 |
| Of those, non-doc/non-translation/non-icon | 177 |

WSJT-Z is a large functional fork, not a small patch. After excluding documentation, translations, and icons, the remaining differences fall into these non-UI areas:

**Build and packaging**

- `CMakeLists.txt`, `CMakeLists.z`, `CMakeCPackOptions.cmake.in`, `bundle_fixup/CMakeLists.txt`, `CMake/Modules/*`, `wsjtx_config.h.in`, `wsjtx.pro`, `package_description.txt`
- Product renamed to WSJT-Z; CPack NSIS generator; install root `C:\WSJT`
- `Versions.cmake` pins WSJT-X 3.0.0

**Network and logging integrations (still ham-radio services)**

- `Network/PSKReporter.cpp/.hpp`, `Network/MessageClient.*`, `Network/NetworkMessage.hpp`
- New `widgets/pskreporterwidget.*` querying `https://retrieve.pskreporter.info/query`
- New `qrzlookup.*` using `https://xmldata.qrz.com/xml/`
- UDP example/control helpers: `UDPExamples/*`
- WSJT-X files `Network/Cloudlog.*` and `Network/eqsl.*` are **absent** from the WSJT-Z tree

**Decoder / modulator / DSP**

- FT8/FT4/FT2/Q65/FST4/WSPR Fortran and C: `lib/ft8*`, `lib/ft8var/*`, `lib/ft4_decode.f90`, `lib/decoder.f90`, `lib/q65_decode.f90`, `lib/wsprd/wsprd.c`, `lib/ptt.c`, SuperFox generator, MAP65/QMAP decoder files
- `Modulator/*`, `Detector/Detector.cpp`, `Audio/soundin.cpp`, `Audio/soundout.*`
- These are decode/TX-audio changes, not network implants

**Radio control**

- Hamlib, HRD, OmniRig, TCI, DXLab, polling, emulated split: `Transceiver/*`

**Logbook and station data**

- `logbook/*`, new `logbook/usstatedb.*`, `USState.db`, `cty.dat`, `ALLCALL7.TXT`
- `tools/rebuild_usstate_db.py` downloads the FCC ULS amateur dump (maintainer tool, not invoked by the GUI)

**Application core**

- `main.cpp`, `Configuration.*`, `commons.h`, `revision_utils.cpp`, `getfile.cpp`, `WSJTXLogging.cpp`, `NonInheritingProcess.cpp`

**UI that also changes behavior**

- `widgets/mainwindow.*` (automation, filters, QRZ, alerts, UDP)
- New `widgets/DXStationMap.*`, `widgets/unfilteredview.*`
- MAP65/QMAP UI and decoder files also differ; the JTverse Windows CI build disables MAP65 (`WSJT_BUILD_MAP65=OFF`)

Checked-in third-party binaries are the same set as WSJT-X for TLS and qthid, with identical hashes (section 4.4). WSJT-X also contains extra prebuilt MAP65 helpers (`qthid.exe`, `fftwf-wisdom.exe`, static libs under `lib/ft2/`) that are not in the WSJT-Z clone used here.

No WSJT-Z `.github` workflows, no submodules, no non-sample git hooks in the release tree.

### 2.2 JTverse `77fcce0` vs WSJT-Z `250aadec`

| Class | Count |
|---|---|
| Files only in WSJT-Z | 0 |
| Files only in JTverse | 50 |
| Content differences | 22 |

JTverse is WSJT-Z plus a bounded delta. Every file present in WSJT-Z is present in JTverse.

**New files (non-UI and UI)**

- `omnijt/*`: settings import, safety overrides, multi-QSO sequencer, multi-stream TX, diagnostics, dummy-load bench, log queue, settings tab, tests and tools
- `widgets/Alpha4MainWindow.cpp`, `widgets/Alpha11MainWindow.cpp`
- `NOTICE.md`

**Changed files and what the non-UI parts touch**

| File | Non-UI effect |
|---|---|
| `CMakeLists.txt` | App name/version, `OMNIJT_RX_ONLY` default ON, OmniRig optional/off, compiles `omnijt/*` |
| `CMake/Modules/FindFFTW3.cmake` | Also links FFTW threads on Windows when present |
| `bundle_fixup/CMakeLists.txt` | Installs `${OMNIJT_APP_NAME}.exe`; PortAudio dir optional |
| `wsjtx_config.h.in` | Adds `OMNIJT_APP_NAME`, `OMNIJT_VERSION`, `OMNIJT_RX_ONLY`, `WSJT_ENABLE_OMNIRIG` |
| `main.cpp` | Application name from `OMNIJT_APP_NAME`; first-launch settings import |
| `Configuration.cpp/.hpp` | RX-only PTT gate; geometry validation; expose settings dialog widget |
| `Modulator/Modulator.cpp/.hpp` | Multi-stream / two-tone playback, fade, dither state |
| `Transceiver/TransceiverBase.cpp` | RX-only blocks tune and PTT-on |
| `Transceiver/TransceiverFactory.cpp` | OmniRig compiled only if `WSJT_ENABLE_OMNIRIG` |
| `Transceiver/HRDTransceiver.cpp` | GCC maybe-uninitialized diagnostic pragma only |
| `lib/decoder.f90`, `lib/map65_mmdec.f90` | Drop unused `timer_common.inc` includes (GCC 16 build fix) |
| `map65/libm65/decode0.f90` | Define `NFFT=32768` (build fix) |
| `widgets/mainwindow.*`, `plotter.*`, `widegraph.*` | Multi-QSO UI and TX-path wiring |
| `README.md` | JTverse documentation |

`omnijt` sources contain **no** `http://`, `QNetwork`, `QProcess`, `CreateProcess`, or download logic. Diagnostics write under the JTverse data folder.

## 3. Malicious-pattern review

### 3.1 Network endpoints

The table lists endpoints the programs can contact or open in the browser, with source locations. Documentation-only URLs (user guide, comments, third-party READMEs) are summarized after the table. Binary `strings` of `JTverse.exe` and WSJT-Z `wsjtx.exe` recovered the same runtime hosts; no extra unexplained host appeared in the main executables.

Classification key: **expected** = normal WSJT-X / WSJT-Z amateur-radio function. **concern** = legitimate feature with a security weakness. **build-only** = used by CI or maintainer scripts, not by the running GUI.

| Endpoint | WSJT-Z location | JTverse location | Class | Notes |
|---|---|---|---|---|
| `report.pskreporter.info:4739` UDP/TCP spots | `Network/PSKReporter.cpp:39` | same | expected | PSK Reporter spotting. JTverse first-launch overrides turn spotting off. |
| `https://retrieve.pskreporter.info/query` | `widgets/pskreporterwidget.cpp:81` | same | expected | PSK Reporter retrieve API; `appcontact` is the WSJT-Z GitHub URL (`:79`) |
| `http://lotw.arrl.org/lotw-user-activity.csv` (HTTPS URL also accepted) | `Configuration.ui:2603`; fetch in `Network/LotWUsers.cpp` | same | expected | LoTW user list. Falls back to HTTP if Qt has no SSL (`LotWUsers.cpp:56-58`) |
| `http://www.country-files.com/bigcty/cty.dat` | `Configuration.cpp:3036` | `Configuration.cpp:3047` | expected | CTY download, user-initiated |
| `https://www.9dx.cc` Fox/SuperFox OTP verify | `Network/FoxVerifier.hpp:13`; `Configuration.ui:3117` | same | expected | Default OTP URL; user-configurable |
| `https://xmldata.qrz.com/xml/` | `qrzlookup.h:22`; `widgets/mainwindow.cpp` QRZ session/lookup | `qrzlookup.h:22`; `widgets/mainwindow.cpp:15716` and `:15771` | expected | Sends QRZ username/password from settings |
| `https://www.qrz.com/db/<call>` | `widgets/mainwindow.cpp` | `widgets/mainwindow.cpp:1437`, `:15471`; `widgets/Alpha4MainWindow.cpp:176` | expected | Opens system browser |
| `http://wsprnet.org/post/` | `Network/wsprnet.cpp:23` | same | expected | WSPR upload. Cleartext HTTP, inherited |
| `https://n0nb.users.sourceforge.net/dll32/libhamlib-4.dll` and `.../dll64/...` | `Configuration.cpp:3096` and `:3101` | `Configuration.cpp:3107` and `:3112` | concern | User-initiated Hamlib DLL download and replace. See finding F3 |
| `https://sourceforge.net/projects/wsjt/files/` | `CMakeLists.txt` `PROJECT_SAMPLES_URL` | `CMakeLists.txt:82`; `SampleDownloader.cpp:96` | expected | Sample downloader default; user can change the URL |
| `https://groups.io/g/WSJT-Z` | `CMakeLists.txt` homepage; About/splash links | same homepage; splash/about | expected | Browser / help links |
| `https://wsjt.sourceforge.io/*.pdf` and `Release_Notes.txt` | Help menu `QDesktopServices` | `widgets/mainwindow.cpp:4092-4122` | expected | Opens browser |
| `https://github.com/sq9fve/wsjt-z` | About box | `widgets/mainwindow.cpp:16203` | expected | Browser link |
| UDP server host/port (default `127.0.0.1:2237`) | `Configuration.cpp` UDP settings | `Configuration.cpp:2131-2134` | expected | Local companion apps (GridTracker, JTAlert, etc.) |
| UDP listen for inbound requests | MessageServer bind `Any`/`AnyIPv4` when enabled | `UDPExamples/MessageServer.cpp:504-507`; start gated in `widgets/mainwindow.cpp:784-787` | concern | Default off (`AcceptUDPRequests` default false). See finding F4 |
| N1MM UDP (default `127.0.0.1:2333`) | Configuration N1MM settings | `Configuration.cpp:2135-2137`; send at `widgets/mainwindow.cpp:9762-9767` | expected | Optional log broadcast |
| `ftp://maia.usno.navy.mil/ser7/tai-utc.dat` | comment in `lib/slasubs.f` | `lib/slasubs.f:118` | not contacted | Comment only; no FTP client in the GUI |
| `https://github.com/Hamlib/Hamlib/releases/download/4.7.2/hamlib-w64-4.7.2.zip` | not in WSJT-Z tree | `.github/workflows/ci.yml:45` | build-only | CI download, no checksum pin. See finding F6 |
| `https://data.fcc.gov/download/pub/uls/complete/l_amat.zip` | `tools/rebuild_usstate_db.py:52` | same | build-only | Maintainer script, not the GUI |
| `https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh` | `doc/build-osx.sh:14` | same | build-only | macOS build helper; pipes remote install script to bash |

IPs in application source are loopback, multicast, or multicast-range tests:

- `127.0.0.1` defaults for UDP/N1MM (`Configuration.cpp`)
- JTverse safety overrides force UDP to `127.0.0.1:2238` (`omnijt/SafetyOverrides.cpp:119`)
- Multicast classification constants in `qt_helpers.hpp`
- Example programs use `239.255.0.0` / `224.0.0.1`

No unexpected public IP address was found in application code.

hamqth.com and qrzcq.com appear in UI/translation strings. WSJT-X 3.0.0 `widgets/mainwindow.cpp:10196` and `:10201` open those sites. The WSJT-Z and JTverse `mainwindow.cpp` files no longer contain those `openUrl` calls. Residual translation strings are not live endpoints.

No Club Log, Cloudlog, or eQSL client was found in WSJT-Z or JTverse. Cloudlog/eQSL sources exist in WSJT-X 3.0.0 and are missing from WSJT-Z.

No telemetry or crash-reporting SDK was found. The only automatic outbound ham-radio reporting is the existing optional PSK Reporter / WSPR / UDP paths.

### 3.2 Process execution

| Site | Location | Class |
|---|---|---|
| `jt9`, helper subprocesses via `QProcess` / `NonInheritingProcess` | `widgets/mainwindow.cpp` (`proc_jt9`, `p1`, `p3`); `NonInheritingProcess.cpp` | expected |
| Alert command: `QProcess::startDetached` | WSJT-Z `widgets/mainwindow.cpp:16308`; JTverse `:16828`; invoked from alert path JTverse `:15171-15177` | concern (F5) |
| `QDesktopServices::openUrl` | help, QRZ, local folders | expected |
| MAP65 starts `map65` / editor processes | `map65/mainwindow.cpp` | expected; not in the JTverse win64 zip |

No `system()`, `WinExec`, or `ShellExecute` calls were found in application C/C++ sources. `CreateProcess` appears only as Qt’s Windows process launcher wrapper in `NonInheritingProcess.cpp`.

Main executables import Qt `QProcess` (`start`, `startDetached`) and KERNEL32 process helpers used by the MinGW/Qt runtime (`OpenProcess`, `TerminateProcess`, job objects). They do not import WinINet, URLMon, or WinHTTP.

### 3.3 File writes, registry, autostart

- Settings and logs go to the application data directory (WSJT-X/WSJT-Z convention). JTverse first-launch import writes `JTverse.ini` in the JTverse data folder and refuses to overwrite a symlink (`omnijt/SettingsImport.cpp:50-57`).
- Hamlib update writes `libhamlib-4_new.dll` / `libhamlib-4_old.dll` next to the executable (`Configuration.cpp` after_hamlib_downloaded). That is an application-directory write, not AppData-only.
- No `HKEY_`, `CurrentVersion\Run`, or autostart registration was found in application sources.
- Qt5Core and Boost.Log import registry APIs; that is normal for Qt settings and Boost, and those DLLs hash-match MSYS2 (JTverse) or are the upstream WSJT-Z bundle (WSJT-Z).
- WSJT-Z NSIS installer strings include `Software\Microsoft\Windows\CurrentVersion` (standard uninstall registration). No `Run` key string was found in the installer.

### 3.4 Credentials and keystrokes

- QRZ password is stored in the INI as `qrzComPw` (`Configuration.cpp:2166`, `:2367`) and sent to `xmldata.qrz.com`. This is WSJT-Z behavior, inherited by JTverse. It is credential handling, not theft.
- No `GetAsyncKeyState` / `SetWindowsHookEx` in application sources. Those imports appear in Qt platform plugins / older Qt5Core, which is normal for Qt key handling.
- No clipboard stealer, browser-credential, or LSASS access pattern was found.

### 3.5 Obfuscation, blobs, checked-in binaries

Checked-in PE files, identical across WSJT-X 3.0.0, WSJT-Z, and JTverse:

| File | SHA-256 |
|---|---|
| `contrib/tls/libcrypto-1_1.dll` | `86370ce5d4aee6f4e50fdccd410178ae96b79492d19b585f184f761788cc6bab` |
| `contrib/tls/libcrypto-1_1-x64.dll` | `ba485625776661186e664cc1fb5b5b460a96406fe05ac2f17ead060eabdd7f84` |
| `contrib/tls/libssl-1_1.dll` | `ebffa1376ccb878e1bb4e3f5cd0ad204d7ef746cb7a90f75f88b4a96d5b83fb1` |
| `contrib/tls/libssl-1_1-x64.dll` | `a2a8ca61ed7490251332e9792f797e76fbcd3afda51d8fed6cc8e7165faae295` |
| `map65/resources/qthid/QtCore4.dll` | `29f06a4500ae33c7bfad216173272291eddc50bea07173698da819936c27297f` |
| `map65/resources/qthid/QtGui4.dll` | `b08b6a44196099ecee879a3923490bafb9dad4db839c83d03bf5dc9beb8ce101` |
| `map65/resources/qthid/mingwm10.dll` | `56a59dae638d9bb45ce729a5d6fdfb0ecbe88b37047e4d6d20dbdef1fc90bd72` |
| `map65/resources/qthid/libgcc_s_dw2-1.dll` | `b35f2a8f4c8f1833f3cdec20739c58e295758ce22021d03d4335043148bd7610` |

These OpenSSL DLLs are also the ones shipped in both Windows packages (hashes match). They are upstream WSJT-X vendored binaries, not introduced by WSJT-Z or JTverse. This audit did not re-download a historical OpenSSL 1.1.1 vendor installer to re-hash them against the original publisher (see section 6).

No `fromBase64` / packed payload loader was found in application sources. `USState.db` is a SQLite callsign-to-state database. `JPLEPH` is the JPL ephemeris file used by WSJT-X.

### 3.6 Download-and-execute

The only download-and-replace path is the Hamlib DLL updater (F3). It downloads a DLL, renames the current `libhamlib-4.dll` aside, and puts the new DLL in place for the next start. It does not execute the download immediately, and it does not verify a hash or Authenticode signature.

CTY, LoTW CSV, and sample downloads write data files, not executables.

### 3.7 CI and remote code

WSJT-Z release tree: no GitHub Actions workflows.

JTverse `.github/workflows/ci.yml`:

- Uses `actions/checkout@v4`, `msys2/setup-msys2@v2`, `actions/upload-artifact@v4`
- Installs MSYS2 packages by name
- Downloads Hamlib 4.7.2 zip with `curl` and does **not** check a published SHA-256 (F6)
- Configures `-DOMNIJT_RX_ONLY=ON`
- Does not upload a GitHub Release

No `curl | bash` in JTverse CI. `doc/build-osx.sh` does pipe the Homebrew installer to bash; that script is documentation for developers, not part of the Windows release build.

JTverse CI triggers on push to `main` and `phase1`, on pull requests, and on `workflow_dispatch`. It does **not** trigger on push to `alpha14`. Recent Actions runs on 2026-12-30 do not include an `alpha14` build.

### 3.8 Build scripts and hooks

- `ss.bat` / `sss.bat` are local `svn status` helpers, leftover from the old WSJT Subversion workflow.
- No submodules.
- No active git hooks in the working tree (only samples).

## 4. Binary analysis

### 4.1 Packages examined

| File | SHA-256 | Notes |
|---|---|---|
| `wsjtz-3.0.0-2.0.23-win64.exe` | `1dfe5fccb539a861dffcd85776284863db13662103ba5647af9e295ee0fd8910` | NSIS 3.04, requires Administrator, **no Authenticode signature** |
| `wsjtz-3.0.0-2.0.23-win32.exe` | `470caa2cba8007bcf136312aa5b2c3c555cdd33ca13b3997f12b67b1c2f908eb` | NSIS, unsigned |
| `JTverse-0.1.0-alpha14-win64.zip` | `8bfadf94c14b6269a55fe36955c57b19dd438f9c739e56cc8e736716f18ce03a` | Zip of 107 files; `bin/JTverse.exe` unsigned |

`innoextract` rejected the WSJT-Z installers (`Not a supported Inno Setup installer`). `file(1)` identified them as Nullsoft installers; 7-Zip extracted them.

Extracted main executables:

| Binary | SHA-256 | Size |
|---|---|---|
| WSJT-Z win64 `bin/wsjtx.exe` | `b2a39a03499e2c45d6d385935463c01a4fb2da1674010025ac177e9d4f4c4b57` | 70,212,459 |
| WSJT-Z win32 `bin/wsjtx.exe` | `3ee7ab2ff794557056ba15bfd09995a712a413e91e78f19c9e80d319a1c1bfdf` | 69,066,115 |
| JTverse `bin/JTverse.exe` | `e32daff6fd19ee6d51108cf288cd79a3823b858b2092f72b65bc836c5dba8a7b` | 64,148,196 |

PE inventory counts: JTverse zip 86 PE files; each WSJT-Z installer 73 PE files (including NSIS plugins and `Uninstall.exe`).

### 4.2 ClamAV

Signatures updated with `freshclam` on 2026-12-30.

| Database | Version | Build time | Signatures |
|---|---|---|---|
| daily.cvd | 28226 | 30 Dec 2026 06:25 +0000 | 355,841 |
| main.cvd | 63 | 16 Dec 2025 23:18 +0000 | 3,287,027 |
| bytecode.cvd | 339 | 11 Sep 2025 08:29 -0400 | 80 |

Engine: ClamAV 1.5.5. `clamscan --version` reported `ClamAV 1.5.5/28226/Wed Dec 30 06:25:04 2026`. Known viruses: 3,628,214.

| Scan | Files | Infected | Result |
|---|---|---|---|
| The three downloaded packages | 3 | 0 | clean (`clamscan` exit 0), 2026-12-30 22:10:39–22:14:23 UTC |
| Extracted JTverse zip, both WSJT-Z installers, plus checked-in TLS/qthid DLLs | 329 | 0 | clean, 2026-12-30 22:14:29–22:18:56 UTC |

### 4.3 YARA

YARA 4.5.0.

| Rule set | Revision | Rules used | Result |
|---|---|---|---|
| Neo23x0 signature-base `yara/` | `1e703c529e2cad86c564aed3b973f7b5ffcdcc32` (2026-12-25) | 744 compiled (14 failed to compile and were skipped) | **0 matches** on JTverse, WSJT-Z win64, WSJT-Z win32 extracts |
| Yara-Rules community subset (`malware`, `packers`, `exploit_kits`, `webshells`, `antidebug_antivm`) | `0f93570194a80d2f2032869055808b0ddcdfb360` (2022-04-12) | 426 compiled | Matches only generic or false-positive rules |

Yara-Rules hits that look alarming, and why they are not treated as malware:

- `spyeye` (`MALW_Miscelanea.yar`): condition is `$spyeye or (any of ($a..$n))`. The hit on `JTverse.exe` and `wsjtx.exe` is the MinGW/Fortran linker symbol `__data_end__`, which contains the substring `data_end`. No `SpyEye` string is present.
- `PoetRat_Python`: rule requires 3 of several strings. Qt/HarfBuzz binaries contain `Affine` plus common words matched by a broad regex (`version|ls|cd|...`). Official MSYS2 `Qt5Gui.dll` contains `Affine` as well.
- `IsPacked` on JTverse `libiconv-2.dll`: the official MSYS2 `mingw-w64-ucrt-x86_64-libiconv-1.19.1-1` DLL produces the same hit, and the hashes match.
- `anti_dbg`, `HasOverlay`, `IsPE64`, `QtFrameWork`, MSVC runtime markers: generic. Official MSYS2 `Qt5Core.dll` also matches `anti_dbg` and `possible_includes_base64_packed_functions`.
- `ASProtect_v132` on WSJT-Z `$PLUGINSDIR/StartMenu.dll`: NSIS plugin, not an application payload.
- `win_hook` on WSJT-Z `Qt5Core.dll`: Qt 5.15.2 imports `SetWindowsHookExW`; expected for that Qt build.

### 4.4 DLL hash comparison

**JTverse zip vs current MSYS2 UCRT64 packages** (repo.msys2.org, files database `ucrt64.files`):

- 67 of 74 DLLs **matched** a current or still-published MSYS2 package file.
- Qt 5.15.19 (`qt5-base 5.15.19+kde+r96-4`, multimedia/serialport/websockets 5.15.19) matched, including plugins.
- FFTW `libfftw3f-3.dll` and `libfftw3f_threads-3.dll` matched `fftw-3.3.11-2`.
- Boost matched `boost-libs-1.93.0-2`.
- GCC runtime (`libgcc`, `libgfortran`, `libgomp`, `libquadmath`, `libstdc++`) matched 16.2.0-9 packages.
- `libharfbuzz-0.dll` did **not** match current `harfbuzz-15.2.0-4` (`91af092b...`). It **did** match still-published `harfbuzz-15.2.0-3`: SHA-256 `e228d8fe0c5afe204032f2d9a3bb948893ce9734ac55c4255b73c428ceace7c5`.
- No MSYS2 candidate (expected):
  - Hamlib: `libhamlib-4.dll` SHA-256 `72f09e0bc1118c11ae0652612d58bd04ba620c4dcf2d4181d8dc39d4af60d28e` **matches** the official Hamlib 4.7.2 win64 zip from GitHub (`hamlib-w64-4.7.2.zip` SHA-256 `8553bc6c5c6032e8debf99c017e98f58fed7e07e7c25d04815dc3e8bbe3304c7`). `libhamlib-4_old.dll` is a byte-identical copy of the same file.
  - OpenSSL 1.1.1 DLLs match `contrib/tls` in the source tree (hashes in 3.5).

**WSJT-Z bundle** uses a different toolchain: Qt 5.15.2 built with GCC 8.1.0, Boost `mgw8` 1.74, Hamlib 4.7.1 (`SHA=d042479a9`). Those DLLs were inventoried and ClamAV/YARA scanned. They were **not** hash-matched to MSYS2 UCRT64, because WSJT-Z is not an MSYS2 UCRT64/GCC 16 build. That comparison is not feasible without the original WSJT-Z/JTSDK package set.

### 4.5 PE imports of the main executables

`JTverse.exe` imports: Hamlib, MinGW runtime, UCRT API sets, Boost, FFTW, Qt5 Core/Gui/Multimedia/Network/PrintSupport/SerialPort/Sql/WebSockets/Widgets. No unexpected DLL.

WSJT-Z `wsjtx.exe` imports the analogous set plus GDI32, OLE32, OLEAUT32, USER32 (OmniRig/COM path). JTverse CI builds with OmniRig off, which matches the missing OLE imports.

No main executable imports URLMon or WinINet download APIs. Network I/O goes through Qt5Network.

### 4.6 VirusTotal

Hash lookup without an API key failed:

- `https://www.virustotal.com/api/v3/files/<sha256>` returned HTTP 401 `AuthenticationRequiredError`
- `https://www.virustotal.com/ui/files/<sha256>` returned `RecaptchaRequiredError`

No file was uploaded. VirusTotal results are therefore **not available** for the WSJT-Z installers or the JTverse zip.

## 5. Findings

### F1 — No malware detected in source or published binaries
Severity: informational (supports the malware question)
Evidence: ClamAV 0 infections on packages and extracts; signature-base YARA 0 matches; source review found no dropper, keylogger, unexpected C2, or obfuscated payload. Verdict is still **concerns** because of F2–F8, not because malware was found.

### F2 — Windows binaries are unsigned
Severity: medium
Evidence: Authenticode security directory size is 0 for `JTverse.exe`, WSJT-Z `wsjtx.exe`, and the WSJT-Z win64 installer. `osslsigncode verify` on the win64 installer: “No signature found”. Users cannot distinguish a rebuilt malicious package from the published one except by checking the published SHA-256.

### F3 — Hamlib updater downloads and replaces a DLL with no integrity check
Severity: medium
Evidence: JTverse `Configuration.cpp:3107-3112` and `:3132-3138`; WSJT-Z `Configuration.cpp:3096-3101`. After download, the code renames `libhamlib-4.dll` to `libhamlib-4_old.dll` and `libhamlib-4_new.dll` to `libhamlib-4.dll`. There is no hash or signature check. The UI still points at `n0nb.users.sourceforge.net`. WSJT-X 3.0.0 already moved this URL to `https://hamlib.sourceforge.net/snapshots-4.7/dll64/libhamlib-4.dll` (`Configuration.cpp:3879-3881`). The feature is user-initiated and documented in the settings tooltip. It is a supply-chain weakness, not a hidden backdoor. The JTverse zip currently ships the official Hamlib 4.7.2 DLL (hash match in 4.4).

### F4 — Optional inbound UDP control can bind on all interfaces
Severity: medium (disabled by default)
Evidence: `AcceptUDPRequests` default false (`Configuration.cpp:2138`). When enabled, `MessageServer::start` binds `QHostAddress::Any` or `AnyIPv4` (`UDPExamples/MessageServer.cpp:504-507`). WSJT-Z README already warns that this unauthenticated control surface can key the transmitter. JTverse first-launch overrides set UDP server to localhost but do not remove the listen feature.

### F5 — Alert action can start a user-configured command line
Severity: low
Evidence: JTverse `widgets/mainwindow.cpp:15171-15177` and `execCmd` at `:16824-16828` (`QProcess::startDetached`). The command comes from the local setting `alertCmdLine`. Empty by default. This is a foot-gun if a hostile INI is imported, not a hardcoded payload. JTverse imports WSJT-Z/WSJT-X INI on first launch.

### F6 — JTverse CI downloads Hamlib without a checksum
Severity: medium
Evidence: `.github/workflows/ci.yml:45` `curl -fsSL https://github.com/Hamlib/Hamlib/releases/download/4.7.2/hamlib-w64-4.7.2.zip`. The zip published for this audit hashed to `8553bc6c...` and its `libhamlib-4.dll` matches the alpha14 zip, so the current official artifact is intact. The workflow would also accept a replaced asset at the same URL.

### F7 — Published JTverse zip is not proven to be a CI build of `77fcce0`
Severity: medium (provenance, not malware)
Evidence:
- `JTverse.exe` contains the path `Z:/workspace/jtverse-alpha14/...`, a local Windows build path, not a GitHub Actions workspace.
- No GitHub Actions run for branch `alpha14` appears in the recent workflow list. CI does not run on `alpha14` pushes.
- File timestamps inside the zip are 2026-12-29 18:20, while tag `v0.1.0-alpha14` is commit `77fcce0` from 2026-12-30.
- Packaged `README.md` SHA-256 `e72118be...` differs from tagged source `README.md` SHA-256 `6ad48dfe...`. The packaged README begins with alpha11/alpha10/alpha9/alpha8 notes that are not in the tagged source README.
- The binary does contain alpha14-era strings (`CLIP FALLBACK ACTIVE`, multi-stream TX text, `OMNIJT` symbols). That is consistent with an alpha14 build, but it is not a reproducible-build proof.

This audit did **not** rebuild Windows binaries from source, so it cannot prove the published `JTverse.exe` is exactly the compiler output of `77fcce0`.

### F8 — README RX-only claim does not match the published alpha14 binary
Severity: low for malware; operational safety issue
Evidence: repository `README.md` says early alpha builds use `OMNIJT_RX_ONLY=1` and that TX/PTT are hard-disabled. CI also sets `-DOMNIJT_RX_ONLY=ON`. The published zip’s `JTverse.exe` contains “Multi-stream TX”, “Enable Tx”, and clip-fallback TX strings. The GitHub release notes for alpha14 describe on-air multi-stream transmit. The published binary is a TX-capable build. That is a documentation mismatch, not evidence of a hidden payload.

### F9 — QRZ password stored in plaintext settings
Severity: low
Evidence: `Configuration.cpp:2166` reads `qrzComPw`; `:2367` writes it back. Inherited from WSJT-Z. Used only for the QRZ XML API.

### F10 — Cleartext HTTP for some expected downloads
Severity: low
Evidence: CTY `http://www.country-files.com/bigcty/cty.dat`; LoTW default `http://lotw.arrl.org/lotw-user-activity.csv`; WSPR `http://wsprnet.org/post/`. Inherited WSJT behavior. An on-path attacker could alter those data files. That is not a backdoor in this codebase.

### F11 — WSJT-Z installer requests Administrator and is NSIS, not Inno
Severity: informational
Evidence: installer manifest `requestedExecutionLevel level="requireAdministrator"`. Extraction required 7-Zip. NSIS plugin DLLs (`System.dll`, `nsDialogs.dll`, `StartMenu.dll`, `UserInfo.dll`) are standard NSIS plugins.

## 6. What could not be verified

1. **Official WSJT-X 3.0.0 source tarball and checksum.** SourceForge `wsjtx-3.0.0` has no source tarball and no published source checksum. The baseline was the official GitHub tag `v3.0.0` at `ab976b1`.
2. **VirusTotal.** No API key; public UI required reCAPTCHA. Hashes were not uploaded.
3. **Reproducible rebuild** of `JTverse.exe` or WSJT-Z `wsjtx.exe` from source. Windows GUI binaries were not rebuilt in this Linux environment.
4. **WSJT-Z DLL provenance against the original JTSDK/MSYS2 package set.** WSJT-Z uses Qt 5.15.2 / GCC 8.1.0 / Hamlib 4.7.1. Those exact vendor packages were not retrieved and hashed.
5. **OpenSSL 1.1.1 `contrib/tls` DLLs against the original publisher installer.** Hashes match across WSJT-X, WSJT-Z, JTverse source, and both Windows packages, and ClamAV/YARA found no infection. The original slproweb or WSJT vendor bytes were not re-downloaded.
6. **Runtime behavior on Windows.** No Windows execution, no live network capture, no confirmation of first-launch settings import on a real machine.
7. **Whether `n0nb.users.sourceforge.net` currently serves a benign Hamlib DLL.** The updater was reviewed in source only; the remote file was not downloaded or executed.
8. **14 signature-base and 7 Yara-Rules files** failed to compile and were skipped.
9. **GitHub source-archive checksum stability.** The v3.0.0 archive hash is recorded, but GitHub does not publish an independent checksum for that auto-generated tarball.

## 7. Scan inventory summary

ClamAV: engine 1.5.5, daily 28226 built 30 Dec 2026 06:25 UTC, 3,628,214 known viruses, 0 infected files.

YARA signature-base (2026-12-25): 0 matches.

YARA community rules: only generic/false-positive matches, reproduced on official MSYS2 libraries where hashes matched.

MSYS2/Hamlib hash check for the JTverse zip: third-party runtime DLLs matched official packages or the official Hamlib 4.7.2 zip, except OpenSSL 1.1.1 which matched the long-standing WSJT-X `contrib/tls` copies.

## 8. Conclusion

Upstream WSJT-Z has not moved past v2.0.23 / `250aadec`. JTverse alpha14 is that tree plus the `omnijt` multi-QSO changes and a short list of build and TX-path edits.

The evidence does **not** show a virus, trojan, backdoor, or other malicious code in WSJT-Z v2.0.23 or in JTverse alpha14 source and the published zip. The overall verdict for each is **concerns**, because the Windows packages are unsigned, the Hamlib DLL updater has no integrity check, UDP control and alert command execution are powerful optional features, and the published JTverse zip cannot be tied to tag `77fcce0` by a CI rebuild or matching packaged README.
