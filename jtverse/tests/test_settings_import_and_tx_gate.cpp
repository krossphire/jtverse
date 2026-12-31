// JTverse 0.1.0-alpha6 offline test suite: SettingsImport (TX build) + TxGate + Diag forceSave
#include "jtverse/src/SettingsImport.hpp"
#include "jtverse/src/MultiStreamTx.hpp"
#include "jtverse/src/Diagnostics.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <iostream>
#include <string>
#include <vector>

extern "C" {
void genft8_ (char*, int*, int*, char*, char*, int*, int, int) {}
void gen_ft8wave_ (int*, int*, int*, float*, float*, float*, float*, float*, int*, int*) {}
void genft4_ (char*, int*, char*, char*, int*, int, int) {}
void gen_ft4wave_ (int*, int*, int*, float*, float*, float*, float*, int*, int*) {}
}

namespace {
int g_pass = 0;
int g_fail = 0;

void check (bool cond, char const * msg)
{
  if (cond)
    {
      ++g_pass;
      std::cout << "  [PASS] " << msg << "\n";
    }
  else
    {
      ++g_fail;
      std::cerr << "  [FAIL] " << msg << "\n";
    }
}

QByteArray readAll (QString const& p)
{
  QFile f {p};
  if (!f.open (QIODevice::ReadOnly)) return {};
  return f.readAll ();
}

void writeAll (QString const& p, QByteArray const& b)
{
  QFile f {p};
  f.open (QIODevice::WriteOnly | QIODevice::Truncate);
  f.write (b);
  f.close ();
}
} // namespace

int main (int argc, char ** argv)
{
  QCoreApplication app (argc, argv);
  std::cout << "=== JTverse 0.1.0-alpha6 TX Gate & Settings Import Offline Tests ===\n\n";

  // ------------------------------------------------------------------
  // 1. SettingsImport tests (TX build vs RX-only build)
  // ------------------------------------------------------------------
  std::cout << "1. SettingsImport (TX build, backup, JTverse preservation, source untouched)\n";
  {
    QTemporaryDir tmp;
    check (tmp.isValid (), "temp dir created");

    QString const realSample = QStringLiteral ("/workspace/k5po-records/wsjtz/WSJT-X_2026-11-24.ini");
    QString const srcIni = tmp.filePath (QStringLiteral ("WSJT-X.ini"));
    QString const dstIni = tmp.filePath (QStringLiteral ("JTverse.ini"));

    QByteArray srcData;
    if (QFileInfo::exists (realSample))
      {
        srcData = readAll (realSample);
      }
    else
      {
        srcData =
          "[Configuration]\r\n"
          "Rig=FlexRadio 6xxx\r\n"
          "CATNetworkPort=127.0.0.1:60000\r\n"
          "PTTMethod=CAT\r\n"
          "SoundInName=DAX Audio RX 1\r\n"
          "SoundOutName=DAX Audio TX (FlexRadio)\r\n"
          "UDPServer=224.0.0.1\r\n"
          "UDPServerPort=2237\r\n"
          "AutoLog=true\r\n"
          "PSKReporter=true\r\n"
          "\r\n"
          "[MainWindow]\r\n"
          "geometry=@ByteArray(ABCD)\r\n";
      }
    writeAll (srcIni, srcData);

    // Pre-existing JTverse.ini from alpha4/alpha5 (had SafetyOverrides + JTverse settings + stale TxUnlock)
    QByteArray const oldDst =
      "[Configuration]\r\n"
      "Rig=None\r\n"
      "PTTMethod=VOX\r\n"
      "SoundOutName=System Default\r\n"
      "PSKReporter=false\r\n"
      "\r\n"
      "[MainWindow]\r\n"
      "geometry=@ByteArray(OLD)\r\n"
      "MultiQSO\\MaxQSOs=3\r\n"
      "MultiQSO\\DupeWindowDays=60\r\n"
      "MultiQSO\\TxUnlock=true\r\n"
      "Diagnostics\\SaveRxWav=true\r\n"
      "\r\n"
      "[MultiQSO]\r\n"
      "Favorites=P5DX,3Y0X\r\n"
      "TxUnlock=true\r\n"
      "\r\n"
      "[Diagnostics]\r\n"
      "MaxAgeDays=21\r\n";
    writeAll (dstIni, oldDst);

    // Run TX-build import (applySafetyOverrides = false)
    auto const r1 = omnijt::importSettingsFromFile (
      srcIni, dstIni, QStringLiteral ("0.1.0-alpha6"), /*applySafetyOverrides=*/false, false);

    check (r1.imported, "TX build import succeeded");
    check (r1.backedUp && QFileInfo::exists (r1.backupPath), "existing JTverse.ini backed up to .bak-<timestamp>");
    check (readAll (r1.backupPath) == oldDst, "backup bytes match previous JTverse.ini exactly");
    check (readAll (srcIni) == srcData, "source WSJT-X.ini bytes 100% unchanged");
    check (r1.statusLine.contains (QStringLiteral ("backup saved")), "status line mentions backup saved");

    QString const merged = QString::fromUtf8 (readAll (dstIni));
    check (merged.contains (QStringLiteral ("[JTverse]")) && merged.contains (QStringLiteral ("ImportedForVersion=0.1.0-alpha6")),
           "JTverse/ImportedForVersion=0.1.0-alpha6 stamped");
    check (merged.contains (QStringLiteral ("MultiQSO\\MaxQSOs=3")), "MainWindow MultiQSO\\MaxQSOs preserved");
    check (merged.contains (QStringLiteral ("MultiQSO\\DupeWindowDays=60")), "MainWindow MultiQSO\\DupeWindowDays preserved");
    check (merged.contains (QStringLiteral ("Diagnostics\\SaveRxWav=true")), "MainWindow Diagnostics\\SaveRxWav preserved");
    check (merged.contains (QStringLiteral ("Favorites=P5DX,3Y0X")), "[MultiQSO] group preserved");
    check (merged.contains (QStringLiteral ("MaxAgeDays=21")), "[Diagnostics] group preserved");
    check (!merged.contains (QStringLiteral ("TxUnlock")), "TxUnlock stripped (never persisted)");

    // Verify TX build did NOT apply SafetyOverrides (radio/audio/UDP/PSK preserved from source)
    QString const srcStr = QString::fromUtf8 (srcData);
    if (srcStr.contains (QStringLiteral ("Rig=")))
      {
        int const p = srcStr.indexOf (QStringLiteral ("Rig="));
        int const e = srcStr.indexOf (QLatin1Char ('\n'), p);
        QString const rigLine = srcStr.mid (p, (e > p ? e - p : srcStr.size () - p)).trimmed ();
        check (merged.contains (rigLine), "Rig setting preserved from source WSJT-Z ini");
      }
    if (srcStr.contains (QStringLiteral ("SoundOutName=")))
      {
        int const p = srcStr.indexOf (QStringLiteral ("SoundOutName="));
        int const e = srcStr.indexOf (QLatin1Char ('\n'), p);
        QString const outLine = srcStr.mid (p, (e > p ? e - p : srcStr.size () - p)).trimmed ();
        check (merged.contains (outLine), "SoundOutName preserved from source WSJT-Z ini");
      }
    if (srcStr.contains (QStringLiteral ("PTTMethod=")))
      {
        int const p = srcStr.indexOf (QStringLiteral ("PTTMethod="));
        int const e = srcStr.indexOf (QLatin1Char ('\n'), p);
        QString const pttLine = srcStr.mid (p, (e > p ? e - p : srcStr.size () - p)).trimmed ();
        check (merged.contains (pttLine), "PTTMethod preserved from source WSJT-Z ini");
      }

    // Second launch with same version: must skip
    auto const r2 = omnijt::importSettingsFromFile (
      srcIni, dstIni, QStringLiteral ("0.1.0-alpha6"), false, false);
    check (!r2.imported && r2.skippedAlreadyCurrent && !r2.backedUp,
           "second launch with same ImportedForVersion skips import");

    // Same-path guard: src == dst must fail safely
    auto const rSame = omnijt::importSettingsFromFile (
      srcIni, srcIni, QStringLiteral ("0.1.0-alpha6"), false, true);
    check (!rSame.imported && !rSame.error.isEmpty (), "same source/dest path rejected");
    check (readAll (srcIni) == srcData, "source still 100% unchanged after rejected same-path call");
  }

  // ------------------------------------------------------------------
  // 2. TX gating logic & digital clip fallback
  // ------------------------------------------------------------------
  std::cout << "\n2. TX gating logic & digital clip fallback\n";
  {
    omnijt::TxGateState g;
    check (!g.dummyLoadTestMode && !g.clipFallbackActive, "TxGateState defaults: dummyLoad=false, clipFallback=false");

    // RX-only build always blocks
    check (g.evaluate (1, true) == omnijt::TxGateDecision::BlockedMultiStreamLock, "RX-only blocks Max QSOs 1");
    check (g.evaluate (3, true) == omnijt::TxGateDecision::BlockedMultiStreamLock, "RX-only blocks Max QSOs 3");

    // TX build, dummy-load OFF
    check (g.evaluate (1, false) == omnijt::TxGateDecision::StockSingleStream, "TX build, dummyLoad=OFF, Max=1 -> StockSingleStream");
    check (g.evaluate (2, false) == omnijt::TxGateDecision::AllowMultiStream, "TX build, dummyLoad=OFF, Max=2 -> AllowMultiStream (normal on-air TX)");
    check (g.evaluate (3, false) == omnijt::TxGateDecision::AllowMultiStream, "TX build, dummyLoad=OFF, Max=3 -> AllowMultiStream (normal on-air TX)");

    // TX build, dummy-load ON
    g.dummyLoadTestMode = true;
    check (g.evaluate (1, false) == omnijt::TxGateDecision::StockSingleStream, "TX build, dummyLoad=ON, Max=1 -> StockSingleStream");
    check (g.evaluate (2, false) == omnijt::TxGateDecision::AllowMultiStream, "TX build, dummyLoad=ON, Max=2 -> AllowMultiStream");
    check (g.evaluate (3, false) == omnijt::TxGateDecision::AllowMultiStream, "TX build, dummyLoad=ON, Max=3 -> AllowMultiStream");

    // Clean buffer passes checkBufferAndLatchClip
    omnijt::MultiStreamTxResult clean;
    clean.ok = true;
    clean.numStreams = 3;
    clean.clippedSamples = 0;
    clean.guardTripped = false;
    clean.waveFloat = { 0.0f, 0.5f, -0.89f, 0.89f };
    check (g.checkBufferAndLatchClip (clean), "clean 3-stream buffer passes clip check");
    check (!g.clipFallbackActive && g.dummyLoadTestMode, "clean buffer keeps dummyLoad active");

    // >3 streams rejected (without latching clip)
    omnijt::MultiStreamTxResult tooMany = clean;
    tooMany.numStreams = 4;
    check (!g.checkBufferAndLatchClip (tooMany), "4-stream buffer rejected by 3-stream cap");
    check (!g.clipFallbackActive, "stream-cap rejection does not latch clip");

    // Clipped buffer trips fallback for rest of session
    omnijt::MultiStreamTxResult clipped = clean;
    clipped.clippedSamples = 1;
    check (!g.checkBufferAndLatchClip (clipped), "clipped buffer rejected");
    check (g.clipFallbackActive && !g.dummyLoadTestMode, "clip latches clipFallbackActive and clears dummyLoadTestMode");
    check (g.evaluate (2, false) == omnijt::TxGateDecision::BlockedClipFallback, "after clip, Max=2 blocked");
    check (g.evaluate (3, false) == omnijt::TxGateDecision::BlockedClipFallback, "after clip, Max=3 blocked");
    g.dummyLoadTestMode = true; // even if forced on, clip fallback wins
    check (g.evaluate (2, false) == omnijt::TxGateDecision::BlockedClipFallback, "clip fallback overrides dummyLoadTestMode for rest of session");
    check (g.evaluate (1, false) == omnijt::TxGateDecision::StockSingleStream, "after clip, Max=1 still allows stock single-stream TX");

    // Float sample > 1.0f trips clip fallback
    omnijt::TxGateState g2;
    g2.dummyLoadTestMode = true;
    omnijt::MultiStreamTxResult overFloat = clean;
    overFloat.waveFloat = { 0.0f, 1.01f, 0.0f };
    check (!g2.checkBufferAndLatchClip (overFloat), "float sample > 1.0 rejected and latches clip");
    check (g2.clipFallbackActive && !g2.dummyLoadTestMode, "float > 1.0 latched clipFallbackActive");
  }

  // ------------------------------------------------------------------
  // 3. Diag::recordTxWav forceSave during dummy-load test mode
  // ------------------------------------------------------------------
  std::cout << "\n3. Diag::recordTxWav forceSave (dummy-load mode)\n";
  {
    QTemporaryDir tmp;
    omnijt::Diag::instance ().resetSession ();
    omnijt::Diag::instance ().setBaseDir (tmp.path ().toStdString ());
    omnijt::DiagConfig dc;
    dc.enabled = false;
    dc.saveTxWav = false;
    omnijt::Diag::instance ().setConfig (dc);

    omnijt::MultiStreamTxResult r;
    r.ok = true;
    r.sampleRate = 48000;
    r.numStreams = 2;
    r.maxQsos = 2;
    r.wavePcm16 = { 0, 1000, -1000, 0 };

    std::string const noForce = omnijt::Diag::instance ().recordTxWav (r, "FT8", "20m", false, false);
    check (noForce.empty (), "SaveTxWav=false skips WAV when forceSave=false");

    std::string const forced = omnijt::Diag::instance ().recordTxWav (r, "FT8", "20m", false, true);
    check (!forced.empty () && QFileInfo::exists (QString::fromStdString (forced)),
           "forceSave=true writes TX WAV to diag/ even when Diagnostics/SaveTxWav is OFF");
  }


  // ------------------------------------------------------------------
  // 4. T3 review edge cases (BOM, Latin-1 bytes, symlink dest, !ok clip latch, empty waveFloat, >= 1.0f)
  // ------------------------------------------------------------------
  std::cout << "\n4. T3 review hardening tests\n";
  {
    QTemporaryDir tmp;
    QString const srcIni = tmp.filePath (QStringLiteral ("src_latin1.ini"));
    QString const dstIni = tmp.filePath (QStringLiteral ("dst_bom.ini"));
    QString const symIni = tmp.filePath (QStringLiteral ("sym_dst.ini"));

    // Source with Latin-1 byte 0xE9 ('e' acute) in SoundOutName and UTF-8 BOM
    QByteArray srcBytes = QByteArray ("\xEF\xBB\xBF[Configuration]\r\nSoundOutName=DAX Caf\xE9 TX\r\nRig=FlexRadio 6xxx\r\n");
    writeAll (srcIni, srcBytes);

    // Existing dest with UTF-8 BOM, quoted version, and nested TxUnlock under [JTverse]
    QByteArray oldDst = QByteArray ("\xEF\xBB\xBF[JTverse]\r\nImportedForVersion=\"0.1.0-alpha5\"\r\nTxUnlock=true\r\n[MultiQSO]\r\nSub\\DummyLoadTestMode=true\r\nFavorites=K5PO\r\n");
    writeAll (dstIni, oldDst);

    auto const r = omnijt::importSettingsFromFile (srcIni, dstIni, QStringLiteral ("0.1.0-alpha6"), false, false);
    check (r.imported, "BOM + Latin-1 import succeeded");
    QByteArray const outBytes = readAll (dstIni);
    check (outBytes.contains ("SoundOutName=DAX Caf\xE9 TX"), "non-UTF-8 Latin-1 byte preserved verbatim (no U+FFFD)");
    check (outBytes.contains ("Favorites=K5PO"), "preserved [MultiQSO] Favorites");
    check (!outBytes.contains ("TxUnlock") && !outBytes.contains ("DummyLoadTestMode"),
           "TxUnlock and DummyLoadTestMode stripped across all sections/subkeys");

    // Symlink destination must be rejected
    QFile::link (srcIni, symIni);
    auto const rSym = omnijt::importSettingsFromFile (srcIni, symIni, QStringLiteral ("0.1.0-alpha6"), false, true);
    check (!rSym.imported && !rSym.error.isEmpty (), "symlink destination rejected");
    check (readAll (srcIni) == srcBytes, "source bytes untouched after symlink rejection");

    // !ok with guardTripped still latches clipFallbackActive
    omnijt::TxGateState g3;
    g3.dummyLoadTestMode = true;
    omnijt::MultiStreamTxResult failGuard;
    failGuard.ok = false;
    failGuard.guardTripped = true;
    failGuard.numStreams = 2;
    check (!g3.checkBufferAndLatchClip (failGuard), "!ok + guardTripped rejected");
    check (g3.clipFallbackActive && !g3.dummyLoadTestMode, "!ok + guardTripped still latches clipFallbackActive");

    // Empty waveFloat rejected without latching clip
    omnijt::TxGateState g4;
    g4.dummyLoadTestMode = true;
    omnijt::MultiStreamTxResult emptyBuf;
    emptyBuf.ok = true;
    emptyBuf.numStreams = 2;
    check (!g4.checkBufferAndLatchClip (emptyBuf), "empty waveFloat rejected");
    check (!g4.clipFallbackActive, "empty waveFloat does not latch clip");

    // Sample == 1.0f rejected and latches clip
    omnijt::MultiStreamTxResult exactOne = emptyBuf;
    exactOne.waveFloat = { 0.0f, 1.0f };
    check (!g4.checkBufferAndLatchClip (exactOne), "sample == 1.0f rejected");
    check (g4.clipFallbackActive && !g4.dummyLoadTestMode, "sample == 1.0f latches clipFallbackActive");
  }

  std::cout << "\nSummary: " << g_pass << " passed, " << g_fail << " failed\n";
  return g_fail == 0 ? 0 : 1;
}
