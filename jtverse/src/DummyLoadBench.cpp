// JTverse, GPL-3, derived from WSJT-X/WSJT-Z

#include "jtverse/src/DummyLoadBench.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace omnijt
{
  namespace
  {
    // One atomic: 0 = off, >0 = loop length. Avoids a torn active/length pair.
    std::atomic<int> g_twoToneLoop {0};
    constexpr double kPi = 3.14159265358979323846;

    uint64_t xs (uint64_t& s)
    {
      if (s == 0) s = 0x9E3779B97F4A7C15ULL;
      uint64_t x = s;
      x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
      s = x;
      return x * 0x2545F4914F6CDD1DULL;
    }
    double u01 (uint64_t& s) { return double (xs (s) >> 11) * (1.0 / 9007199254740992.0); }

    std::string csvField (std::string s)
    {
      if (s.find_first_of (",\"\r\n") == std::string::npos) return s;
      std::string o = "\"";
      for (char c : s) { if (c == '"') o += '"'; o += c; }
      return o + "\"";
    }

    std::string attText (double db)
    {
      char buf[32];
      double const r = std::round (db);
      if (std::abs (db - r) < 0.05) std::snprintf (buf, sizeof (buf), "%d", int (r));
      else std::snprintf (buf, sizeof (buf), "%.1f", db);
      std::string o (buf);
      for (char& c : o) if (c == ',') c = '.';
      return o;
    }
  }

  int BenchPowerState::activate (int currentSliderUnits)
  {
    if (active) return benchUnits;
    normalUnits = std::max (0, std::min (kSliderMaxUnits, currentSliderUnits));
    benchUnits = std::min (kSliderMaxUnits, normalUnits + kBenchExtraAttenDb * kSliderUnitsPerDb);
    active = true;
    return benchUnits;
  }

  int BenchPowerState::deactivate ()
  {
    active = false;
    return normalUnits;
  }

  void BenchPowerState::noteSliderChanged (int sliderUnits)
  {
    if (active) benchUnits = sliderUnits;
    else normalUnits = sliderUnits;
  }

  int clampStreamSelector (int selector)
  {
    return std::max (1, std::min (MultiStreamTx::kMaxStreams, selector));
  }

  int effectiveStreamCount (int selector, int maxQsos, int activeSlots)
  {
    if (activeSlots <= 0) return 0;
    int const s = clampStreamSelector (selector);
    int const m = std::max (1, std::min (MultiStreamTx::kMaxStreams, maxQsos));
    int const a = std::min (MultiStreamTx::kMaxStreams, activeSlots);
    return std::max (1, std::min (s, std::min (m, a)));
  }

  std::string utcStampIso (int64_t utcSec)
  {
    std::time_t const t = std::time_t (utcSec);
    std::tm tm {};
#ifdef _WIN32
    gmtime_s (&tm, &t);
#else
    gmtime_r (&t, &tm);
#endif
    char buf[24];
    std::snprintf (buf, sizeof (buf), "%04d%02d%02dT%02d%02d%02dZ",
                   tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
  }

  std::string dummyLoadWavName (int64_t utcSec, int streams, double benchAttenDb, bool twoTone)
  {
    std::string n = "dl_" + utcStampIso (utcSec) + "_";
    if (twoTone) n += "2tone";
    else n += std::to_string (std::max (1, std::min (3, streams))) + "st";
    n += "_att-" + attText (benchAttenDb) + "dB.wav";
    return n;
  }

  std::string dummyLoadCsvHeader ()
  {
    return "utc,band,dial_hz,offsets_hz,streams,kind,peak_dbfs,per_stream_db,bench_att_db,clip_result";
  }

  std::string dummyLoadCsvLine (DummyLoadLogRow const& r)
  {
    std::string offs;
    for (std::size_t i = 0; i < r.offsetsHz.size (); ++i)
      {
        char b[24];
        std::snprintf (b, sizeof (b), "%.1f", r.offsetsHz[i]);
        if (i) offs += ";";
        std::string bs (b);
        for (char& c : bs) if (c == ',') c = '.';
        offs += bs;
      }
    auto dot = [] (char const* b) { std::string o (b); for (char& c : o) if (c == ',') c = '.'; return o; };
    char b1[32], b2[32], b3[32];
    std::snprintf (b1, sizeof (b1), "%.2f", r.peakDbfs);
    std::snprintf (b2, sizeof (b2), "%.2f", r.perStreamDb);
    std::snprintf (b3, sizeof (b3), "%.1f", r.benchAttenDb);
    std::string const numStr = std::to_string (r.streams) + "," + r.kind + "," + dot (b1) + "," + dot (b2)
      + "," + dot (b3) + "," + r.clipResult;
    return utcStampIso (r.utcSec) + "," + csvField (r.band) + "," + std::to_string (r.dialHz)
      + "," + csvField (offs) + "," + numStr;
  }

  MultiStreamTxResult generateTwoTone (
    double f1Hz, double f2Hz, double durationSec, double targetPeakDbfs, bool ramps, uint64_t ditherSeed)
  {
    MultiStreamTxResult res;
    res.sampleRate = MultiStreamTx::kSampleRate;
    res.maxQsos = 2;
    res.numStreams = 2;
    double const fs = double (MultiStreamTx::kSampleRate);
    int const n = std::max (1, int (std::llround (durationSec * fs)));
    res.numSamples = n;
    double const target = std::pow (10.0, std::min (targetPeakDbfs, -0.1) / 20.0);
    res.targetPeakLinear = target;
    // Each tone gets half the target; the coherent sum peaks at the target.
    double const a = target / 2.0;
    res.perStreamGain = a;
    res.perStreamPowerRelSingleDb = 20.0 * std::log10 (a / target);
    res.freqsHz = {f1Hz, f2Hz};
    res.messagesSent = {"two-tone", "two-tone"};

    // 10 ms raised-cosine ramps at both ends.
    int const ramp = std::min (n / 2, int (0.010 * fs));
    std::vector<double> sumBuf (static_cast<std::size_t> (n));
    double peak = 0.0;
    for (int i = 0; i < n; ++i)
      {
        double const t = double (i) / fs;
        double v = a * std::sin (2.0 * kPi * f1Hz * t) + a * std::sin (2.0 * kPi * f2Hz * t);
        double env = 1.0;
        if (ramps && ramp > 0 && i < ramp) env = 0.5 * (1.0 - std::cos (kPi * double (i) / ramp));
        else if (ramps && ramp > 0 && i >= n - ramp) env = 0.5 * (1.0 - std::cos (kPi * double (n - 1 - i) / ramp));
        v *= env;
        sumBuf[std::size_t (i)] = v;
        peak = std::max (peak, std::abs (v));
      }
    // Normalize so the measured summed peak is exactly the target.
    double const scale = (peak > 0.0) ? target / peak : 1.0;
    res.waveFloat.resize (std::size_t (n));
    double sumSq = 0.0;
    double fp = 0.0;
    for (int i = 0; i < n; ++i)
      {
        float const f = float (sumBuf[std::size_t (i)] * scale);
        res.waveFloat[std::size_t (i)] = f;
        sumSq += double (f) * double (f);
        fp = std::max (fp, std::abs (double (f)));
      }
    res.peakLinear = fp;
    res.peakDbfs = fp > 0 ? 20.0 * std::log10 (fp) : -120.0;
    res.rmsLinear = std::sqrt (sumSq / double (n));
    res.rmsDbfs = res.rmsLinear > 0 ? 20.0 * std::log10 (res.rmsLinear) : -120.0;
    res.paprDb = res.peakDbfs - res.rmsDbfs;

    uint64_t st = ditherSeed ? ditherSeed : 0x5A17C0FFEE1234ULL;
    res.wavePcm16.resize (std::size_t (n));
    int clipped = 0;
    for (int i = 0; i < n; ++i)
      {
        double const s = double (res.waveFloat[std::size_t (i)]);
        if (!std::isfinite (s)) { ++clipped; res.wavePcm16[std::size_t (i)] = 0; continue; }   // L1
        if (s > 1.0 || s < -1.0) ++clipped;
        double const q = std::round (s * 32767.0 + (u01 (st) - u01 (st)));
        res.wavePcm16[std::size_t (i)] = int16_t (q > 32767.0 ? 32767.0 : (q < -32768.0 ? -32768.0 : q));
      }
    res.clippedSamples = clipped;
    res.ok = true;
    return res;
  }

  void setTwoTonePlayback (bool on, int loopSamples)
  {
    g_twoToneLoop.store ((on && loopSamples > 0) ? loopSamples : 0);
  }
  bool twoTonePlaybackActive () { return g_twoToneLoop.load () > 0; }
  int twoToneLoopSamples () { return g_twoToneLoop.load (); }
}
