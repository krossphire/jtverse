# JTverse Upstream Sync Guide

JTverse is a GPL-3.0 fork of **WSJT-Z** (currently synced to **v2.0.24**, commit `aac975da`, which is based on **WSJT-X 3.0.0**).

## Design for fast, low-overhead upstream syncs

1. **Single `jtverse/` tree:** All JTverse code, UI, hooks, tests, tools, and release scripts live under `jtverse/`.
2. **Marked stock hooks:** Every line added to a stock WSJT-Z file carries a `JTVERSE-HOOK: <name>` comment so conflicts and silent upstream shifts are immediately searchable:
   ```bash
   git grep -n "JTVERSE-HOOK:"
   ```
3. **Consolidated settings:** All JTverse settings live under a single flat `[JTverse]` section in `JTverse.ini` (`SchemaVersion=1`), completely separate from stock WSJT-Z/WSJT-X groups.
4. **Line endings:** Stock WSJT-Z files retain their exact upstream line endings (mostly CRLF, with a few LF files such as `CMakeLists.txt`, `widgets/mainwindow.cpp`, and `lib/decoder.f90`). Never bulk-convert stock files.
5. **Merge-safe audio hooks:** `Modulator/Modulator.cpp` carries explicit hooks in `start`, `tune`, `close`, `if (m_tuning)` (`modulator-tune-twotone-guard`), and the precomputed `wave[]` sample loop. Always review all 5 `Modulator` hooks on every sync.

## Routine WSJT-Z update workflow

WSJT-X updates normally arrive through WSJT-Z releases. To check or merge a new WSJT-Z tag:

1. **Dry-run conflict check (read-only):**
   ```bash
   tools/sync-upstream.sh --dry-run
   ```
2. **Start a sync branch (from a clean worktree, never on `main`):**
   ```bash
   tools/sync-upstream.sh --wsjtz v2.0.25
   ```
   The script fetches upstream tags into isolated `refs/tags-wsjtz/*` and `refs/tags-wsjtx/*` namespaces (with `pushurl=DISABLED`) and runs `git merge --no-ff --no-commit` using `zdiff3` conflict markers.
3. **Resolve conflicts & audit hooks:**
   - Check every `JTVERSE-HOOK:` site, especially `Modulator/Modulator.cpp` (two-tone and multi-stream paths) and `Transceiver/TransceiverBase.cpp` (RX-only PTT guards).
   - Verify stock-file line endings match the incoming WSJT-Z tag.
4. **Verify before committing:**
   - Run all portable test suites + `test_tweaks` + `test_settings_migration`.
   - Build one Windows Release binary (`-DOMNIJT_RX_ONLY=OFF -DCMAKE_CXX_FLAGS="-UBOOST_USE_WINAPI_VERSION"`) and run the Wine smoke tests (no keying).
5. **Publish only with maintainer approval:** Never merge to `main`, tag, or publish a release without Andrew's (K5PO) explicit go.

## Selective WSJT-X backports

Direct merges against official WSJT-X (`https://github.com/WSJTX/wsjtx`) show dozens to hundreds of conflicts that come from WSJT-Z itself diverging from WSJT-X, not from JTverse. When an official WSJT-X fix is needed before WSJT-Z adopts it, cherry-pick or backport the specific commit onto a feature branch and document it here.

## Automated read-only upstream check

`.github/workflows/jtverse-upstream-check.yml` runs weekly (and on manual dispatch) with `contents: read` permissions only. It dry-merges the latest WSJT-Z and WSJT-X tags against the current branch using `git merge-tree` and writes a conflict summary to the GitHub Actions job summary. It never pushes or opens PRs.
