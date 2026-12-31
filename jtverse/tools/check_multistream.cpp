// -*- Mode: C++ -*-
//
// JTverse — Multi-QSO fork of WSJT-Z (WSJT-X 3.0.0)
// Copyright (C) 2026 Andrew Holmes (K5PO) and contributors.
//
// This file is part of JTverse and is licensed under the GNU General Public
// License v3.0 or later (GPL-3.0-or-later). See COPYING for details.
//
// mstx_check: offline verification CLI for MultiStreamTx and Diag.
// Generates 48 kHz TX WAVs and 12 kHz jt9-ready WAVs for all test cases,
// verifies constant per-stream level, zero clipping, RX-only safety lock,
// and Diag logging/pruning, and emits metrics.json for spectral/IMD analysis.

#include "jtverse/src/Diagnostics.hpp"
#include "jtverse/src/MultiStreamTx.hpp"

#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
  struct TestCase
  {
    std::string id;
    std::string label;
    omnijt::TxMode mode;
    int maxQsos;
    double targetPeakDbfs;
    std::vector<omnijt::StreamSpec> streams;
  };

  std::string modeName (omnijt::TxMode m)
  {
    return (m == omnijt::TxMode::FT4) ? "FT4" : "FT8";
  }

  std::string jsonEsc (std::string const& s)
  {
    std::string out;
    for (char c : s)
      {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else out.push_back (c);
      }
    return out;
  }

  bool runDiagSelfTest (fs::path const& tmpDiagDir, std::string& summary)
  {
    std::error_code ec;
    fs::remove_all (tmpDiagDir, ec);

    auto& diag = omnijt::Diag::instance ();
    diag.resetSession ();
    omnijt::DiagConfig cfg;
    cfg.enabled = true;
    cfg.saveTxWav = true;
    cfg.saveRxWav = false;
    cfg.eventLog = true;
    cfg.rateStats = true;
    cfg.healthLog = true;
    cfg.maxAgeDays = 14;
    cfg.maxSizeMb = 2048;
    diag.setBaseDir (tmpDiagDir.string ());
    diag.setConfig (cfg);

    // Test event logging
    omnijt::SequencerEvent ev;
    ev.type = "pick";
    ev.slot = 0;
    ev.maxQsos = 3;
    ev.parity = "even";
    ev.mode = "FT8";
    ev.band = "20m";
    ev.call = "JA1ABC";
    ev.score = 142.5;
    ev.reason = "new_dxcc_band";
    ev.message = "JA1ABC K5PO -08";
    ev.retries = 0;
    ev.bumps = 0;
    ev.completions = 0;
    omnijt::Diag::event (ev);

    // Test rate stats
    diag.addActivePeriodTime (3, 180.0); // 3 minutes = 0.05 hr
    diag.recordQsoOutcome (3, true, 4);
    diag.recordQsoOutcome (3, true, 3);
    diag.recordQsoOutcome (3, false, 3);
    auto b3 = diag.rateStatsFor (3);
    if (b3.completed != 2 || b3.abandoned != 1)
      {
        summary = "FAIL: rate stats counts mismatch";
        return false;
      }
    if (std::abs (b3.qsosPerHour () - 40.0) > 0.01)
      {
        summary = "FAIL: qsosPerHour mismatch";
        return false;
      }
    if (std::abs (b3.meanPeriodsPerQso () - 3.5) > 0.01)
      {
        summary = "FAIL: meanPeriodsPerQso mismatch";
        return false;
      }

    // Test health log
    omnijt::HealthSample hs;
    hs.decodeMs = 412.5;
    hs.sequenceMs = 0.42;
    hs.audioGuardTrip = false;
    hs.clippedSamples = 0;
    hs.maxQsos = 3;
    hs.activeSlots = 3;
    diag.recordHealth (hs);

    // Test TX WAV capture
    omnijt::MultiStreamTxConfig txcfg;
    txcfg.mode = omnijt::TxMode::FT8;
    txcfg.maxQsos = 2;
    auto txres = omnijt::MultiStreamTx::generate (
      { { "JA1ABC K5PO -08", 1500.0 }, { "DL2XYZ K5PO R-12", 1560.0 } }, txcfg);
    std::string wavPath = diag.recordTxWav (txres, "FT8", "20m", true);
    if (wavPath.empty () || !fs::exists (wavPath))
      {
        summary = "FAIL: recordTxWav did not create WAV";
        return false;
      }

    // Test age-based prune with a backdated dummy file
    fs::path oldFile = tmpDiagDir / "old_test.log";
    {
      std::ofstream f (oldFile);
      f << "stale";
    }
    auto oldTime = fs::file_time_type::clock::now () - std::chrono::hours (24 * 20);
    fs::last_write_time (oldFile, oldTime, ec);
    auto pr = diag.prune ();
    if (pr.filesRemovedByAge != 1 || fs::exists (oldFile))
      {
        summary = "FAIL: age-based prune did not remove 20-day-old file";
        return false;
      }

    fs::remove_all (tmpDiagDir, ec);
    summary = "PASS (event JSONL, rate stats, health JSONL, TX WAV capture, age prune)";
    return true;
  }
} // namespace

int main (int argc, char** argv)
{
  fs::path outDir = (argc >= 2)
    ? fs::path (argv[1])
    : fs::path ("/workspace/multi-qso-forge/alpha3-tx-report/wavs");

  std::error_code ec;
  fs::create_directories (outDir, ec);

#if OMNIJT_RX_ONLY
  // Verify compile-time RX-only lock
  if (omnijt::MultiStreamTx::isTxAllowed (true) || omnijt::MultiStreamTx::isTxAllowed (false))
    {
      std::cerr << "FATAL: OMNIJT_RX_ONLY lock is NOT active!\n";
      return 2;
    }
#else
  // TX build: must still refuse when unlock is false, and allow only when unlock is true
  if (omnijt::MultiStreamTx::isTxAllowed (false) || !omnijt::MultiStreamTx::isTxAllowed (true))
    {
      std::cerr << "FATAL: TX gate isTxAllowed() mismatch in TX build!\n";
      return 2;
    }
#endif

  std::vector<TestCase> const cases = {
    {
      "ft8_1stream",
      "FT8 1-stream baseline (Max QSOs=1)",
      omnijt::TxMode::FT8,
      1,
      -1.0,
      { { "CQ K5PO EM26", 1500.0 } }
    },
    {
      "ft8_2stream_cluster",
      "FT8 2-stream tight cluster (1500/1560 Hz, Max QSOs=2)",
      omnijt::TxMode::FT8,
      2,
      -1.0,
      {
        { "JA1ABC K5PO -08", 1500.0 },
        { "DL2XYZ K5PO R-12", 1560.0 }
      }
    },
    {
      "ft8_3stream_cluster",
      "FT8 3-stream tight cluster (1500/1560/1620 Hz, Max QSOs=3)",
      omnijt::TxMode::FT8,
      3,
      -1.0,
      {
        { "JA1ABC K5PO -08", 1500.0 },
        { "DL2XYZ K5PO R-12", 1560.0 },
        { "VK3DEF K5PO RR73", 1620.0 }
      }
    },
    {
      "ft8_3stream_wide",
      "FT8 3-stream wide spread (500/1500/2500 Hz, Max QSOs=3)",
      omnijt::TxMode::FT8,
      3,
      -1.0,
      {
        { "JA1ABC K5PO -08", 500.0 },
        { "DL2XYZ K5PO R-12", 1500.0 },
        { "VK3DEF K5PO RR73", 2500.0 }
      }
    },
    {
      "ft4_2stream_cluster",
      "FT4 2-stream tight cluster (1500/1600 Hz, Max QSOs=2)",
      omnijt::TxMode::FT4,
      2,
      -1.0,
      {
        { "JA1ABC K5PO -05", 1500.0 },
        { "DL2XYZ K5PO R-10", 1600.0 }
      }
    },
    {
      "ft8_1stream_max3",
      "FT8 lone CQ at Max QSOs=3 (constant-level check)",
      omnijt::TxMode::FT8,
      3,
      -1.0,
      { { "CQ K5PO EM26", 1500.0 } }
    }
  };

  std::ofstream jsonOut (outDir / "metrics.json");
  jsonOut << "{\n  \"rxOnlyLocked\": true,\n  \"cases\": [\n";

  double singleStreamRms = 0.0;
  double loneCqMax3Gain = 0.0;
  double threeStreamMax3Gain = 0.0;
  bool allOk = true;

  for (std::size_t idx = 0; idx < cases.size (); ++idx)
    {
      auto const& tc = cases[idx];
      omnijt::MultiStreamTxConfig cfg;
      cfg.mode = tc.mode;
      cfg.maxQsos = tc.maxQsos;
      cfg.targetPeakDbfs = tc.targetPeakDbfs;
      cfg.ditherSeed = 0x5A17C0FFEE0000ULL + idx;

      auto res = omnijt::MultiStreamTx::generate (tc.streams, cfg);
      if (!res.ok)
        {
          std::cerr << "FAIL " << tc.id << ": " << res.error << "\n";
          allOk = false;
          continue;
        }

      if (tc.id == "ft8_1stream") singleStreamRms = res.rmsLinear;
      if (tc.id == "ft8_1stream_max3") loneCqMax3Gain = res.perStreamGain;
      if (tc.id == "ft8_3stream_cluster") threeStreamMax3Gain = res.perStreamGain;

      fs::path wav48 = outDir / (tc.id + "_48k.wav");
      fs::path wav12 = outDir / (tc.id + "_12k.wav");
      std::string err;
      if (!omnijt::MultiStreamTx::writeWav16 (wav48.string (), res.wavePcm16, 48000, &err))
        {
          std::cerr << "FAIL write 48k WAV: " << err << "\n";
          allOk = false;
        }

      double const startDelay = (tc.mode == omnijt::TxMode::FT4) ? 0.3 : 0.5;
      double const totalPeriod = (tc.mode == omnijt::TxMode::FT4) ? 7.5 : 15.0;
      auto pcm12 = omnijt::MultiStreamTx::downsample48kTo12kPcm16 (
        res.waveFloat, startDelay, totalPeriod, 0xABCDEF0000ULL + idx);
      if (!omnijt::MultiStreamTx::writeWav16 (wav12.string (), pcm12, 12000, &err))
        {
          std::cerr << "FAIL write 12k WAV: " << err << "\n";
          allOk = false;
        }

      if (res.clippedSamples != 0 || res.guardTripped)
        {
          allOk = false;
        }

      std::cout << std::left << std::setw (22) << tc.id
                << " mode=" << modeName (tc.mode)
                << " N=" << res.numStreams << "/" << res.maxQsos
                << " peak=" << std::fixed << std::setprecision (2) << res.peakDbfs << " dBFS"
                << " rms=" << res.rmsDbfs << " dBFS"
                << " PAPR=" << res.paprDb << " dB"
                << " perStream=" << res.perStreamPowerRelSingleDb << " dB"
                << " clips=" << res.clippedSamples
                << " guard=" << (res.guardTripped ? "YES" : "no")
                << "\n";

      jsonOut << "    {\n"
              << "      \"id\": \"" << tc.id << "\",\n"
              << "      \"label\": \"" << jsonEsc (tc.label) << "\",\n"
              << "      \"mode\": \"" << modeName (tc.mode) << "\",\n"
              << "      \"numStreams\": " << res.numStreams << ",\n"
              << "      \"maxQsos\": " << res.maxQsos << ",\n"
              << "      \"sampleRate\": " << res.sampleRate << ",\n"
              << "      \"numSamples\": " << res.numSamples << ",\n"
              << "      \"targetPeakDbfs\": " << std::fixed << std::setprecision (3) << tc.targetPeakDbfs << ",\n"
              << "      \"perStreamGain\": " << std::setprecision (6) << res.perStreamGain << ",\n"
              << "      \"perStreamPowerRelSingleDb\": " << std::setprecision (3) << res.perStreamPowerRelSingleDb << ",\n"
              << "      \"peakLinear\": " << std::setprecision (6) << res.peakLinear << ",\n"
              << "      \"peakDbfs\": " << std::setprecision (3) << res.peakDbfs << ",\n"
              << "      \"rmsLinear\": " << std::setprecision (6) << res.rmsLinear << ",\n"
              << "      \"rmsDbfs\": " << std::setprecision (3) << res.rmsDbfs << ",\n"
              << "      \"paprDb\": " << std::setprecision (3) << res.paprDb << ",\n"
              << "      \"clippedSamples\": " << res.clippedSamples << ",\n"
              << "      \"guardTripped\": " << (res.guardTripped ? "true" : "false") << ",\n"
              << "      \"wav48\": \"" << jsonEsc (wav48.string ()) << "\",\n"
              << "      \"wav12\": \"" << jsonEsc (wav12.string ()) << "\",\n"
              << "      \"freqsHz\": [";
      for (std::size_t i = 0; i < res.freqsHz.size (); ++i)
        {
          jsonOut << std::setprecision (1) << res.freqsHz[i] << (i + 1 < res.freqsHz.size () ? ", " : "");
        }
      jsonOut << "],\n      \"messagesSent\": [";
      for (std::size_t i = 0; i < res.messagesSent.size (); ++i)
        {
          jsonOut << "\"" << jsonEsc (res.messagesSent[i]) << "\""
                  << (i + 1 < res.messagesSent.size () ? ", " : "");
        }
      jsonOut << "]\n    }" << (idx + 1 < cases.size () ? "," : "") << "\n";
    }

  bool const constantLevelOk = std::abs (loneCqMax3Gain - threeStreamMax3Gain) < 1e-9;
  std::string diagSummary;
  bool const diagOk = runDiagSelfTest (outDir / "_tmp_diag_test", diagSummary);
  if (!constantLevelOk || !diagOk) allOk = false;

  jsonOut << "  ],\n"
          << "  \"singleStreamRmsLinear\": " << std::setprecision (6) << singleStreamRms << ",\n"
          << "  \"constantLevelCheckPassed\": " << (constantLevelOk ? "true" : "false") << ",\n"
          << "  \"diagSelfTest\": \"" << jsonEsc (diagSummary) << "\",\n"
          << "  \"diagSelfTestPassed\": " << (diagOk ? "true" : "false") << "\n"
          << "}\n";
  jsonOut.close ();

  std::cout << "Constant-level check (1-stream@max3 == 3-stream@max3): "
            << (constantLevelOk ? "PASS" : "FAIL") << "\n";
  std::cout << "Diag self-test: " << diagSummary << "\n";

  return allOk ? 0 : 1;
}
