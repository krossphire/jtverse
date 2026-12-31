// -*- Mode: C++ -*-
//
// JTverse — Multi-QSO fork of WSJT-Z (WSJT-X 3.0.0)
// Copyright (C) 2026 Andrew Holmes (K5PO) and contributors.
//
// This file is part of JTverse and is licensed under the GNU General Public
// License v3.0 or later (GPL-3.0-or-later). See COPYING for details.
//
// Diag: local-only diagnostics and performance capture layer for JTverse.
// Writes to %LOCALAPPDATA%\JTverse\diag\ (no network uploads).
// Captures:
//   (a) every TX buffer as a 48 kHz 16-bit WAV (including simulated RX-only TX)
//   (b) optional RX period WAV capture toggle (coordinates with WSJT-X Save > All)
//   (c) sequencer event log (JSONL, per period per slot) via Diag::event(...)
//   (d) session rate stats at Max QSOs 1/2/3 (QSOs/hr, completion/abandon, mean periods)
//   (e) per-period health metrics (decode time, sequencing time, audio-guard/clip trips)
// Auto-prunes by age (default 14 days) and total size (default 2048 MB).

#ifndef OMNIJT_DIAG_HPP_
#define OMNIJT_DIAG_HPP_

#include "jtverse/src/MultiStreamTx.hpp"

#include <cstdint>
#include <mutex>
#include <string>

namespace omnijt
{
  struct DiagConfig
  {
    bool enabled {true};
    bool saveTxWav {true};
    bool saveRxWav {false};      // Default OFF; coordinates with WSJT-X Save > All
    bool eventLog {true};
    bool rateStats {true};
    bool healthLog {true};
    int maxAgeDays {14};
    int maxSizeMb {2048};        // 2 GB default cap
  };

  struct SequencerEvent
  {
    std::string type;            // "pick", "tx", "retry", "bump", "complete", "abandon", "guard", "period"
    int slot {-1};               // 0..2, or -1 for period-level
    int maxQsos {1};
    std::string parity;          // "even" or "odd"
    std::string mode;            // "FT8" or "FT4"
    std::string band;            // e.g. "20m"
    std::string call;
    double score {0.0};
    std::string reason;
    std::string message;
    int retries {0};
    int bumps {0};
    int completions {0};
  };

  struct RateBucketStats
  {
    RateBucketStats () = default;
    explicit RateBucketStats (int m) : maxQsos (m) {}
    int maxQsos {1};
    int completed {0};
    int abandoned {0};
    int64_t totalPeriods {0};
    double activeSeconds {0.0};

    double qsosPerHour () const;
    double completionRate () const;
    double abandonRate () const;
    double meanPeriodsPerQso () const;
  };

  struct HealthSample
  {
    double decodeMs {0.0};
    double sequenceMs {0.0};
    bool audioGuardTrip {false};
    int clippedSamples {0};
    int maxQsos {1};
    int activeSlots {0};
  };

  struct PruneSummary
  {
    int filesRemovedByAge {0};
    int filesRemovedBySize {0};
    uint64_t bytesFreed {0};
    uint64_t remainingBytes {0};
  };

  class Diag
  {
  public:
    static Diag& instance ();

    // Convenience static API so alpha2's sequencer can call omnijt::Diag::event(...)
    static void event (SequencerEvent const& ev);

    void setBaseDir (std::string const& dir);
    std::string baseDir () const;

    void setConfig (DiagConfig const& cfg);
    DiagConfig config () const;

    // (a) Save a TX audio buffer as WAV under <baseDir>/tx/.
    // Returns the written file path, or empty string if disabled/failed.
    std::string recordTxWav (
      MultiStreamTxResult const& result,
      std::string const& mode,
      std::string const& band,
      bool rxOnlySimulated,
      bool forceSave = false);

    // (c) Append one sequencer event to <baseDir>/events_YYYYMMDD.jsonl.
    void recordEvent (SequencerEvent const& ev);

    // (d) Track QSO completion/abandonment and active time per Max QSOs (1/2/3).
    void recordQsoOutcome (int maxQsos, bool completed, int periodsTaken);
    void addActivePeriodTime (int maxQsos, double periodSeconds);
    RateBucketStats rateStatsFor (int maxQsos) const;
    void writeSessionStats ();

    // (e) Append one per-period health record to <baseDir>/health_YYYYMMDD.jsonl.
    void recordHealth (HealthSample const& sample);

    // Auto-prune <baseDir> by maxAgeDays and maxSizeMb.
    PruneSummary prune ();

    // Reset in-memory session counters (useful for tests).
    void resetSession ();

  private:
    Diag () = default;
    void ensureDirsLocked () const;
    static std::string utcIsoNow ();
    static std::string utcDateCompact ();
    static std::string utcStampCompact ();
    static std::string jsonEscape (std::string const& s);
    void writeSessionStatsLocked () const;

    mutable std::mutex m_mutex;
    std::string m_baseDir;
    DiagConfig m_cfg;
    RateBucketStats m_buckets[3] { RateBucketStats (1), RateBucketStats (2), RateBucketStats (3) };
    int m_txWavCounter {0};
    int64_t m_totalGuardTrips {0};
    int64_t m_totalClippedSamples {0};
  };
} // namespace omnijt

#endif // OMNIJT_DIAG_HPP_
