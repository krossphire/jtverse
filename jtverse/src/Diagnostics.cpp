// -*- Mode: C++ -*-
//
// JTverse — Multi-QSO fork of WSJT-Z (WSJT-X 3.0.0)
// Copyright (C) 2026 Andrew Holmes (K5PO) and contributors.
//
// This file is part of JTverse and is licensed under the GNU General Public
// License v3.0 or later (GPL-3.0-or-later). See COPYING for details.

#include "jtverse/src/Diagnostics.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <sys/stat.h>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#endif

namespace
{
  inline int clampInt (int v, int lo, int hi)
  {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
  }

  std::string joinPath (std::string const& a, std::string const& b)
  {
    if (a.empty ()) return b;
    char const last = a[a.size () - 1];
    if (last == '/' || last == '\\') return a + b;
    return a + "/" + b;
  }

  void makeDirSingle (std::string const& p)
  {
    if (p.empty ()) return;
#ifdef _WIN32
    _mkdir (p.c_str ());
#else
    mkdir (p.c_str (), 0755);
#endif
  }

  void makeDirsRecursive (std::string const& dir)
  {
    if (dir.empty ()) return;
    std::string cur;
    for (std::size_t i = 0; i < dir.size (); ++i)
      {
        char const c = dir[i];
        cur.push_back (c);
        if ((c == '/' || c == '\\') && i > 0)
          {
            // Skip Windows drive root like "C:/"
            if (!(cur.size () == 3 && cur[1] == ':'))
              {
                makeDirSingle (cur);
              }
          }
      }
    makeDirSingle (cur);
  }

  struct PruneFileEntry
  {
    std::string path;
    uint64_t size;
    std::time_t mtime;
  };

  void collectFilesRecursive (std::string const& dir, std::vector<PruneFileEntry>& out)
  {
    DIR* d = opendir (dir.c_str ());
    if (!d) return;
    struct dirent* ent = nullptr;
    while ((ent = readdir (d)) != nullptr)
      {
        std::string const name (ent->d_name);
        if (name == "." || name == "..") continue;
        std::string const full = joinPath (dir, name);
        struct stat st {};
        if (stat (full.c_str (), &st) != 0) continue;
        if (S_ISDIR (st.st_mode))
          {
            collectFilesRecursive (full, out);
          }
        else if (S_ISREG (st.st_mode))
          {
            PruneFileEntry fe;
            fe.path = full;
            fe.size = static_cast<uint64_t> (st.st_size);
            fe.mtime = st.st_mtime;
            out.push_back (fe);
          }
      }
    closedir (d);
  }
} // namespace

namespace omnijt
{
  double RateBucketStats::qsosPerHour () const
  {
    if (activeSeconds <= 0.0) return 0.0;
    return (static_cast<double> (completed) * 3600.0) / activeSeconds;
  }

  double RateBucketStats::completionRate () const
  {
    int const total = completed + abandoned;
    if (total <= 0) return 0.0;
    return static_cast<double> (completed) / static_cast<double> (total);
  }

  double RateBucketStats::abandonRate () const
  {
    int const total = completed + abandoned;
    if (total <= 0) return 0.0;
    return static_cast<double> (abandoned) / static_cast<double> (total);
  }

  double RateBucketStats::meanPeriodsPerQso () const
  {
    if (completed <= 0) return 0.0;
    return static_cast<double> (totalPeriods) / static_cast<double> (completed);
  }

  Diag& Diag::instance ()
  {
    static Diag inst;
    return inst;
  }

  void Diag::event (SequencerEvent const& ev)
  {
    instance ().recordEvent (ev);
  }

  void Diag::setBaseDir (std::string const& dir)
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    m_baseDir = dir;
    if (m_cfg.enabled && !m_baseDir.empty ())
      {
        ensureDirsLocked ();
      }
  }

  std::string Diag::baseDir () const
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    return m_baseDir;
  }

  void Diag::setConfig (DiagConfig const& cfg)
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    m_cfg = cfg;
    if (m_cfg.maxAgeDays < 1) m_cfg.maxAgeDays = 1;
    if (m_cfg.maxSizeMb < 10) m_cfg.maxSizeMb = 10;
    if (m_cfg.enabled && !m_baseDir.empty ())
      {
        ensureDirsLocked ();
      }
  }

  DiagConfig Diag::config () const
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    return m_cfg;
  }

  void Diag::ensureDirsLocked () const
  {
    if (m_baseDir.empty ()) return;
    makeDirsRecursive (m_baseDir);
    makeDirsRecursive (joinPath (m_baseDir, "tx"));
  }

  std::string Diag::utcIsoNow ()
  {
    auto const now = std::chrono::system_clock::now ();
    std::time_t const t = std::chrono::system_clock::to_time_t (now);
    std::tm tmUtc {};
#ifdef _WIN32
    gmtime_s (&tmUtc, &t);
#else
    gmtime_r (&t, &tmUtc);
#endif
    char buf[32];
    std::snprintf (buf, sizeof (buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                   tmUtc.tm_year + 1900, tmUtc.tm_mon + 1, tmUtc.tm_mday,
                   tmUtc.tm_hour, tmUtc.tm_min, tmUtc.tm_sec);
    return std::string (buf);
  }

  std::string Diag::utcDateCompact ()
  {
    auto const now = std::chrono::system_clock::now ();
    std::time_t const t = std::chrono::system_clock::to_time_t (now);
    std::tm tmUtc {};
#ifdef _WIN32
    gmtime_s (&tmUtc, &t);
#else
    gmtime_r (&t, &tmUtc);
#endif
    char buf[16];
    std::snprintf (buf, sizeof (buf), "%04d%02d%02d",
                   tmUtc.tm_year + 1900, tmUtc.tm_mon + 1, tmUtc.tm_mday);
    return std::string (buf);
  }

  std::string Diag::utcStampCompact ()
  {
    auto const now = std::chrono::system_clock::now ();
    std::time_t const t = std::chrono::system_clock::to_time_t (now);
    std::tm tmUtc {};
#ifdef _WIN32
    gmtime_s (&tmUtc, &t);
#else
    gmtime_r (&t, &tmUtc);
#endif
    char buf[24];
    std::snprintf (buf, sizeof (buf), "%04d%02d%02d_%02d%02d%02d",
                   tmUtc.tm_year + 1900, tmUtc.tm_mon + 1, tmUtc.tm_mday,
                   tmUtc.tm_hour, tmUtc.tm_min, tmUtc.tm_sec);
    return std::string (buf);
  }

  std::string Diag::jsonEscape (std::string const& s)
  {
    std::string out;
    out.reserve (s.size () + 8);
    for (unsigned char c : s)
      {
        switch (c)
          {
          case '"':  out += "\\\""; break;
          case '\\': out += "\\\\"; break;
          case '\n': out += "\\n"; break;
          case '\r': out += "\\r"; break;
          case '\t': out += "\\t"; break;
          default:
            if (c < 0x20)
              {
                char hex[8];
                std::snprintf (hex, sizeof (hex), "\\u%04x", static_cast<unsigned> (c));
                out += hex;
              }
            else
              {
                out.push_back (static_cast<char> (c));
              }
          }
      }
    return out;
  }

  std::string Diag::recordTxWav (
    MultiStreamTxResult const& result,
    std::string const& mode,
    std::string const& band,
    bool rxOnlySimulated,
    bool forceSave)
  {
    std::string pathStr;
    bool shouldPrune = false;
    {
      std::lock_guard<std::mutex> lock (m_mutex);
      if ((!forceSave && (!m_cfg.enabled || !m_cfg.saveTxWav)) || m_baseDir.empty () || !result.ok)
        {
          return {};
        }
      ensureDirsLocked ();
      ++m_txWavCounter;
      std::string safeBand = band.empty () ? "unknown" : band;
      for (char& c : safeBand)
        {
          if (!std::isalnum (static_cast<unsigned char> (c))) c = '_';
        }
      std::ostringstream name;
      name << utcStampCompact ()
           << "_" << (mode.empty () ? "FT8" : mode)
           << "_" << safeBand
           << "_" << result.numStreams << "of" << result.maxQsos
           << (rxOnlySimulated ? "_rxonly" : "")
           << "_" << m_txWavCounter << ".wav";
      pathStr = joinPath (joinPath (m_baseDir, "tx"), name.str ());
      if (!MultiStreamTx::writeWav16 (pathStr, result.wavePcm16, result.sampleRate))
        {
          return {};
        }
      // G11: do not prune synchronously from recordTxWav on the GUI thread;
      // rely on startup prune (mainwindow.cpp) and the manual menu action.
      (void)shouldPrune;
    }
    return pathStr;
  }

  void Diag::recordEvent (SequencerEvent const& ev)
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    if (!m_cfg.enabled || !m_cfg.eventLog || m_baseDir.empty ()) return;
    ensureDirsLocked ();

    std::string const p = joinPath (m_baseDir, "events_" + utcDateCompact () + ".jsonl");
    std::ofstream out (p.c_str (), std::ios::app);
    if (!out) return;

    out << "{"
        << "\"ts\":\"" << utcIsoNow () << "\","
        << "\"type\":\"" << jsonEscape (ev.type) << "\","
        << "\"slot\":" << ev.slot << ","
        << "\"maxQsos\":" << ev.maxQsos << ","
        << "\"parity\":\"" << jsonEscape (ev.parity) << "\","
        << "\"mode\":\"" << jsonEscape (ev.mode) << "\","
        << "\"band\":\"" << jsonEscape (ev.band) << "\","
        << "\"call\":\"" << jsonEscape (ev.call) << "\","
        << "\"score\":" << std::fixed << std::setprecision (2) << ev.score << ","
        << "\"reason\":\"" << jsonEscape (ev.reason) << "\","
        << "\"message\":\"" << jsonEscape (ev.message) << "\","
        << "\"retries\":" << ev.retries << ","
        << "\"bumps\":" << ev.bumps << ","
        << "\"completions\":" << ev.completions
        << "}\n";
  }

  void Diag::recordQsoOutcome (int maxQsos, bool completed, int periodsTaken)
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    int const idx = clampInt (maxQsos, 1, 3) - 1;
    if (completed)
      {
        ++m_buckets[idx].completed;
        m_buckets[idx].totalPeriods += std::max (1, periodsTaken);
      }
    else
      {
        ++m_buckets[idx].abandoned;
      }
    if (m_cfg.enabled && m_cfg.rateStats && !m_baseDir.empty ())
      {
        writeSessionStatsLocked ();
      }
  }

  void Diag::addActivePeriodTime (int maxQsos, double periodSeconds)
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    int const idx = clampInt (maxQsos, 1, 3) - 1;
    if (periodSeconds > 0.0)
      {
        m_buckets[idx].activeSeconds += periodSeconds;
      }
  }

  RateBucketStats Diag::rateStatsFor (int maxQsos) const
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    int const idx = clampInt (maxQsos, 1, 3) - 1;
    return m_buckets[idx];
  }

  void Diag::writeSessionStats ()
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    if (!m_cfg.enabled || !m_cfg.rateStats || m_baseDir.empty ()) return;
    writeSessionStatsLocked ();
  }

  void Diag::writeSessionStatsLocked () const
  {
    ensureDirsLocked ();
    std::string const p = joinPath (m_baseDir, "session_stats.json");
    std::ofstream out (p.c_str (), std::ios::trunc);
    if (!out) return;

    out << "{\n"
        << "  \"updatedUtc\": \"" << utcIsoNow () << "\",\n"
        << "  \"totalAudioGuardTrips\": " << m_totalGuardTrips << ",\n"
        << "  \"totalClippedSamples\": " << m_totalClippedSamples << ",\n"
        << "  \"buckets\": [\n";
    for (int i = 0; i < 3; ++i)
      {
        auto const& b = m_buckets[i];
        out << "    {\n"
            << "      \"maxQsos\": " << b.maxQsos << ",\n"
            << "      \"completed\": " << b.completed << ",\n"
            << "      \"abandoned\": " << b.abandoned << ",\n"
            << "      \"activeSeconds\": " << std::fixed << std::setprecision (1) << b.activeSeconds << ",\n"
            << "      \"qsosPerHour\": " << std::fixed << std::setprecision (2) << b.qsosPerHour () << ",\n"
            << "      \"completionRate\": " << std::fixed << std::setprecision (4) << b.completionRate () << ",\n"
            << "      \"abandonRate\": " << std::fixed << std::setprecision (4) << b.abandonRate () << ",\n"
            << "      \"meanPeriodsPerQso\": " << std::fixed << std::setprecision (2) << b.meanPeriodsPerQso () << "\n"
            << "    }" << (i < 2 ? "," : "") << "\n";
      }
    out << "  ]\n}\n";
  }

  void Diag::recordHealth (HealthSample const& sample)
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    if (sample.audioGuardTrip) ++m_totalGuardTrips;
    m_totalClippedSamples += std::max (0, sample.clippedSamples);
    if (!m_cfg.enabled || !m_cfg.healthLog || m_baseDir.empty ()) return;
    ensureDirsLocked ();

    std::string const p = joinPath (m_baseDir, "health_" + utcDateCompact () + ".jsonl");
    std::ofstream out (p.c_str (), std::ios::app);
    if (!out) return;

    out << "{"
        << "\"ts\":\"" << utcIsoNow () << "\","
        << "\"decodeMs\":" << std::fixed << std::setprecision (3) << sample.decodeMs << ","
        << "\"sequenceMs\":" << std::fixed << std::setprecision (3) << sample.sequenceMs << ","
        << "\"audioGuardTrip\":" << (sample.audioGuardTrip ? "true" : "false") << ","
        << "\"clippedSamples\":" << sample.clippedSamples << ","
        << "\"maxQsos\":" << sample.maxQsos << ","
        << "\"activeSlots\":" << sample.activeSlots
        << "}\n";
  }

  PruneSummary Diag::prune ()
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    PruneSummary summary;
    if (m_baseDir.empty ()) return summary;

    std::vector<PruneFileEntry> allFiles;
    collectFilesRecursive (m_baseDir, allFiles);

    std::time_t const now = std::time (nullptr);
    std::time_t const maxAgeSec = static_cast<std::time_t> (std::max (1, m_cfg.maxAgeDays)) * 86400;

    std::vector<PruneFileEntry> kept;
    kept.reserve (allFiles.size ());
    for (auto const& f : allFiles)
      {
        if (now > f.mtime && (now - f.mtime) > maxAgeSec)
          {
            if (std::remove (f.path.c_str ()) == 0)
              {
                ++summary.filesRemovedByAge;
                summary.bytesFreed += f.size;
              }
          }
        else
          {
            kept.push_back (f);
          }
      }

    uint64_t totalBytes = 0;
    for (auto const& f : kept) totalBytes += f.size;

    uint64_t const maxBytes = static_cast<uint64_t> (std::max (10, m_cfg.maxSizeMb)) * 1024ULL * 1024ULL;
    if (totalBytes > maxBytes)
      {
        std::sort (kept.begin (), kept.end (),
                   [] (PruneFileEntry const& a, PruneFileEntry const& b) { return a.mtime < b.mtime; });
        for (auto const& f : kept)
          {
            if (totalBytes <= maxBytes) break;
            if (std::remove (f.path.c_str ()) == 0)
              {
                ++summary.filesRemovedBySize;
                summary.bytesFreed += f.size;
                totalBytes -= f.size;
              }
          }
      }

    summary.remainingBytes = totalBytes;
    return summary;
  }

  void Diag::resetSession ()
  {
    std::lock_guard<std::mutex> lock (m_mutex);
    for (int i = 0; i < 3; ++i)
      {
        m_buckets[i] = RateBucketStats (i + 1);
      }
    m_txWavCounter = 0;
    m_totalGuardTrips = 0;
    m_totalClippedSamples = 0;
  }
} // namespace omnijt
