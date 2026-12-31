// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Offline-only forced 2 -> 3 -> 2 level test. Writes WAV files; never opens a
// radio or audio device and is not part of the application UI.
//
// usage: slot3_render <output-dir> [--ft4] [--target-dbfs=-1.0]

#include "jtverse/src/MultiStreamTx.hpp"
#include "jtverse/src/Slot3Level.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace omnijt;

namespace {
double db (double x) { return x > 0.0 ? 20.0 * std::log10 (x) : -120.0; }
}

int main (int argc, char** argv)
{
  if (argc < 2)
    {
      std::cerr << "usage: slot3_render <output-dir> [--ft4] [--target-dbfs=-1.0]\n";
      return 2;
    }
  fs::path const outDir = argv[1];
  MultiStreamTxConfig cfg;
  cfg.mode = TxMode::FT8;
  cfg.maxQsos = 3;
  cfg.targetPeakDbfs = -1.0;
  for (int i = 2; i < argc; ++i)
    {
      std::string const a = argv[i];
      if (a == "--ft4") cfg.mode = TxMode::FT4;
      else if (a.rfind ("--target-dbfs=", 0) == 0)
        {
          try { cfg.targetPeakDbfs = std::stod (a.substr (14)); }
          catch (...) { std::cerr << "invalid target peak\n"; return 2; }
          if (!std::isfinite (cfg.targetPeakDbfs) || cfg.targetPeakDbfs < -60.0 || cfg.targetPeakDbfs > -1.0)
            { std::cerr << "target peak must be between -60 and -1 dBFS\n"; return 2; }
        }
      else { std::cerr << "unknown option: " << a << "\n"; return 2; }
    }

  std::error_code ec;
  fs::create_directories (outDir, ec);
  if (ec) { std::cerr << ec.message () << "\n"; return 1; }

  bool const ft4 = cfg.mode == TxMode::FT4;
  std::string const mode = ft4 ? "ft4" : "ft8";
  int const sr = MultiStreamTx::kSampleRate;
  std::size_t const periodLen = static_cast<std::size_t> (sr * (ft4 ? 7.5 : 15.0));
  std::size_t const delay = static_cast<std::size_t> (sr / 2);

  struct Step { int streams; int expectedDivisor; char const* expectedReason; };
  std::vector<Step> const steps = {
    {2, 2, ""},
    {3, 3, "opened"},
    {3, 3, ""},
    {2, 3, ""},
    {2, 3, ""},
    {2, 2, "stepped-down"},
    {2, 2, ""}
  };
  std::vector<std::string> const all = {
    "W1AAA K5PO -08", "W2BBB K5PO R-12", "W3CCC K5PO -15"
  };

  Slot3LevelSchedule schedule;
  std::vector<int16_t> timeline;
  std::ofstream csv (outDir / (mode + "_peaks.csv"));
  csv << "tx_period,file,streams,divisor,per_stream_db,reason,target_peak_linear,float_peak_linear,wav_peak_linear,wav_peak_dbfs,first_sample,last_sample,max_adjacent_step,clipped_samples\n";
  csv << std::fixed << std::setprecision (6);
  std::cout << std::fixed << std::setprecision (6);

  for (std::size_t p = 0; p < steps.size (); ++p)
    {
      auto const& st = steps[p];
      cfg.levelDivisor = schedule.decideAtPeriodStart (true, 3, st.streams);
      auto offsets = MultiStreamTx::defaultClusterOffsets (1000.0, st.streams, cfg.mode);
      std::vector<StreamSpec> specs;
      for (int i = 0; i < st.streams; ++i)
        specs.push_back ({all[static_cast<std::size_t> (i)], offsets[static_cast<std::size_t> (i)]});
      cfg.ditherSeed = 0x5A17C0FFEE1234ULL + p;
      auto const r = MultiStreamTx::generate (specs, cfg);
      if (!r.ok)
        { std::cerr << "period " << p + 1 << ": " << r.error << "\n"; return 1; }
      if (delay + r.wavePcm16.size () > periodLen)
        { std::cerr << "waveform does not fit in period\n"; return 1; }

      std::vector<int16_t> period (periodLen, 0);
      std::copy (r.wavePcm16.begin (), r.wavePcm16.end (), period.begin () + static_cast<std::ptrdiff_t> (delay));

      std::ostringstream name;
      name << mode << "_tx" << (p + 1) << "_" << st.streams << "streams_level" << cfg.levelDivisor << ".wav";
      std::string error;
      if (!MultiStreamTx::writeWav16 ((outDir / name.str ()).string (), period, sr, &error))
        { std::cerr << "write failed: " << error << "\n"; return 1; }

      double wavPeak = 0.0, maxStep = 0.0;
      int prev = 0;
      for (auto v : period)
        {
          wavPeak = std::max (wavPeak, std::abs (static_cast<int> (v)) / 32768.0);
          maxStep = std::max (maxStep, std::abs (static_cast<int> (v) - prev) / 32768.0);
          prev = v;
        }
      maxStep = std::max (maxStep, std::abs (prev) / 32768.0);

      csv << p + 1 << "," << name.str () << "," << st.streams << "," << cfg.levelDivisor << ","
          << r.perStreamPowerRelSingleDb << "," << (schedule.reason ().empty () ? "none" : schedule.reason ()) << ","
          << r.targetPeakLinear << "," << r.peakLinear << "," << wavPeak << "," << db (wavPeak) << ","
          << period.front () << "," << period.back () << "," << maxStep << "," << r.clippedSamples << "\n";
      std::cout << "TX " << p + 1 << ": streams=" << st.streams
                << " divisor=" << cfg.levelDivisor
                << " reason=" << (schedule.reason ().empty () ? "none" : schedule.reason ())
                << " float_peak=" << r.peakLinear
                << " wav_peak=" << wavPeak << " (" << db (wavPeak) << " dBFS)"
                << " target=" << r.targetPeakLinear
                << " " << name.str () << "\n";

      if (r.peakLinear <= 0.0 || wavPeak <= 0.0)
        { std::cerr << "silent waveform; link the real Fortran generators\n"; return 1; }
      if (r.clippedSamples || r.guardTripped || r.peakLinear > r.targetPeakLinear + 1e-7
          || wavPeak > r.targetPeakLinear)
        { std::cerr << "composite peak exceeded targetPeak or audio guard tripped\n"; return 1; }
      if (cfg.levelDivisor != st.expectedDivisor || schedule.reason () != st.expectedReason)
        { std::cerr << "unexpected level schedule\n"; return 1; }

      if (p > 0) timeline.insert (timeline.end (), periodLen, 0); // receive period
      timeline.insert (timeline.end (), period.begin (), period.end ());
    }

  std::string error;
  if (!MultiStreamTx::writeWav16 ((outDir / (mode + "_sequence.wav")).string (), timeline, sr, &error))
    { std::cerr << "write failed: " << error << "\n"; return 1; }
  return 0;
}
