// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Offline report-compensation WAV renderer. Not part of the application UI.
//
// usage: comp_render <output-dir> [--target-dbfs=-1.0]

#include "jtverse/src/MultiStreamTx.hpp"
#include "jtverse/src/ReportCompensation.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace omnijt;

namespace {

double db (double x) { return x > 0.0 ? 20.0 * std::log10 (x) : -120.0; }

struct Tone { double amp; double hz; };

// Digital-domain cubic model y = x^3. Not an RF measurement.
// 2*fi - fj coefficient 3/4; fi + fj - fk coefficient 3/2 for distinct tones.
double worstImd3RelWeakestDb (std::vector<Tone> const& tones)
{
  double weakest = tones.empty () ? 0.0 : tones.front ().amp;
  for (auto const& t : tones) weakest = std::min (weakest, t.amp);
  if (weakest <= 0.0) return -120.0;

  std::map<long long, double> products;
  auto add = [&] (double hz, double amp) {
    long long key = std::llround (hz * 10.0);
    products[key] += amp;
  };
  int const n = static_cast<int> (tones.size ());
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j)
      {
        if (i == j) continue;
        add (2.0 * tones[i].hz - tones[j].hz, 0.75 * tones[i].amp * tones[i].amp * tones[j].amp);
      }
  for (int i = 0; i < n; ++i)
    for (int j = i + 1; j < n; ++j)
      for (int k = 0; k < n; ++k)
        {
          if (k == i || k == j) continue;
          add (tones[i].hz + tones[j].hz - tones[k].hz, 1.5 * tones[i].amp * tones[j].amp * tones[k].amp);
        }

  double worst = 0.0;
  for (auto const& p : products) worst = std::max (worst, p.second);
  return db (worst / weakest);
}

double wavPeak (std::vector<int16_t> const& pcm)
{
  double peak = 0.0;
  for (auto v : pcm) peak = std::max (peak, std::abs (static_cast<int> (v)) / 32768.0);
  return peak;
}

} // namespace

int main (int argc, char** argv)
{
  if (argc < 2)
    {
      std::cerr << "usage: comp_render <output-dir> [--target-dbfs=-1.0]\n";
      return 2;
    }
  fs::path const outDir = argv[1];
  double targetDbfs = -1.0;
  for (int i = 2; i < argc; ++i)
    {
      std::string const a = argv[i];
      if (a.rfind ("--target-dbfs=", 0) == 0) targetDbfs = std::stod (a.substr (14));
      else { std::cerr << "unknown option: " << a << "\n"; return 2; }
    }
  std::error_code ec;
  fs::create_directories (outDir, ec);

  int const sr = MultiStreamTx::kSampleRate;
  std::size_t const periodLen = static_cast<std::size_t> (sr * 15);
  std::size_t const delay = static_cast<std::size_t> (sr / 2);

  std::ofstream csv (outDir / "comp_peaks.csv");
  csv << "case,file,streams,divisor,scales,weight_db,float_peak,wav_peak,wav_peak_dbfs,target_peak,imd3_worst_rel_weakest_db,clipped\n";
  csv << std::fixed << std::setprecision (6);
  std::cout << std::fixed << std::setprecision (6);

  struct Case
  {
    std::string name;
    int maxQsos;
    int divisor;
    std::vector<std::string> msgs;
    std::vector<std::pair<std::string, std::string>> reports; // call, report
  };

  std::vector<Case> cases = {
    {"2stream_weak_low", 2, 2, {"W1AAA K5PO -18", "W2BBB K5PO -04"}, {{"W1AAA", "-18"}, {"W2BBB", "-04"}}},
    {"2stream_weak_high", 2, 2, {"W2BBB K5PO -04", "W1AAA K5PO -18"}, {{"W1AAA", "-18"}, {"W2BBB", "-04"}}},
    {"3stream_weak_low", 3, 3, {"W1AAA K5PO -20", "W2BBB K5PO -04", "W3CCC K5PO -06"}, {{"W1AAA", "-20"}, {"W2BBB", "-04"}, {"W3CCC", "-06"}}},
    {"3stream_weak_high", 3, 3, {"W2BBB K5PO -04", "W3CCC K5PO -06", "W1AAA K5PO -20"}, {{"W1AAA", "-20"}, {"W2BBB", "-04"}, {"W3CCC", "-06"}}},
  };

  bool ok = true;
  auto renderOne = [&] (std::string const& name, int maxQsos, int divisor,
                        std::vector<std::string> const& msgs, std::vector<double> const& scales,
                        std::vector<int16_t>* periodOut) {
    MultiStreamTxConfig cfg;
    cfg.mode = TxMode::FT8;
    cfg.maxQsos = maxQsos;
    cfg.levelDivisor = divisor;
    cfg.targetPeakDbfs = targetDbfs;
    cfg.txUnlockSetting = true;
    cfg.streamScales = scales;
    auto offsets = MultiStreamTx::defaultClusterOffsets (1000.0, static_cast<int> (msgs.size ()), cfg.mode);
    std::vector<StreamSpec> specs;
    for (std::size_t i = 0; i < msgs.size (); ++i) specs.push_back ({msgs[i], offsets[i]});
    auto r = MultiStreamTx::generate (specs, cfg);
    if (!r.ok) { std::cerr << name << ": " << r.error << "\n"; ok = false; return; }
    std::vector<int16_t> period (periodLen, 0);
    std::copy (r.wavePcm16.begin (), r.wavePcm16.end (), period.begin () + static_cast<std::ptrdiff_t> (delay));
    std::string const file = name + ".wav";
    std::string error;
    if (!MultiStreamTx::writeWav16 ((outDir / file).string (), period, sr, &error))
      { std::cerr << error << "\n"; ok = false; return; }

    std::vector<Tone> tones;
    double even = r.perStreamGain;
    for (std::size_t i = 0; i < specs.size (); ++i)
      {
        double scale = i < scales.size () ? scales[i] : 1.0;
        tones.push_back ({even * scale, specs[i].freqHz});
      }
    double const wp = wavPeak (period);
    double const imd = worstImd3RelWeakestDb (tones);
    std::ostringstream sc, wd;
    for (std::size_t i = 0; i < scales.size (); ++i)
      {
        if (i) { sc << ";"; wd << ";"; }
        sc << scales[i];
        wd << (scales[i] > 0 ? 20.0 * std::log10 (scales[i]) : -120.0);
      }
    csv << name << "," << file << "," << msgs.size () << "," << divisor << ","
        << sc.str () << "," << wd.str () << "," << r.peakLinear << "," << wp << ","
        << db (wp) << "," << r.targetPeakLinear << "," << imd << "," << r.clippedSamples << "\n";
    std::cout << name << ": streams=" << msgs.size ()
              << " weights_db=" << wd.str ()
              << " float_peak=" << r.peakLinear
              << " wav_peak=" << wp << " (" << db (wp) << " dBFS)"
              << " target=" << r.targetPeakLinear
              << " imd3_worst_rel_weakest=" << imd << " dB"
              << " clipped=" << r.clippedSamples << "\n";
    if (r.peakLinear <= 0.0 || wp <= 0.0) { std::cerr << "silent waveform\n"; ok = false; }
    if (r.clippedSamples || r.guardTripped || wp > r.targetPeakLinear + 1e-6 || r.peakLinear > r.targetPeakLinear + 1e-6)
      { std::cerr << "peak exceeded target or clipped\n"; ok = false; }
    if (periodOut) *periodOut = std::move (period);
  };

  for (auto const& cs : cases)
    {
      // Standard +/-1.5 dB cap case
      ReportCompensation comp15;
      for (auto const& rp : cs.reports) comp15.noteReport (rp.first, rp.second);
      auto d15 = comp15.decide (true, cs.msgs, {});
      renderOne (cs.name + "_1p5db", cs.maxQsos, cs.divisor, cs.msgs, d15.scale, nullptr);

      // Escalated +/-3.0 dB cap case (weak partner W1AAA repeated message after our TX)
      ReportCompensation comp30;
      for (auto const& rp : cs.reports)
        {
          DecodedInput di;
          di.fromCall = rp.first;
          di.toCall = "K5PO";
          di.kind = MessageKind::Report;
          di.report = rp.second;
          comp30.noteDecode (di, "K5PO");
        }
      auto dFirst = comp30.decide (true, cs.msgs, {});
      comp30.noteTransmitted (cs.msgs, dFirst.scale);
      {
        DecodedInput rep;
        rep.fromCall = "W1AAA";
        rep.toCall = "K5PO";
        rep.kind = MessageKind::Report;
        rep.report = cs.reports[0].second;
        comp30.noteDecode (rep, "K5PO");
      }
      auto d30 = comp30.decide (true, cs.msgs, {});
      renderOne (cs.name + "_3db", cs.maxQsos, cs.divisor, cs.msgs, d30.scale, nullptr);

      // Even reference for the same tones, for comparison.
      std::vector<double> even (cs.msgs.size (), 1.0);
      renderOne (cs.name + "_even", cs.maxQsos, cs.divisor, cs.msgs, even, nullptr);
    }

  // Sequence where weights change across period boundaries.
  // TX1 even (no reports), TX2 first reports, TX3 reports change, TX4 reports equalize.
  struct Seq { std::vector<std::pair<std::string, std::string>> reports; };
  std::vector<Seq> seq = {
    {{}},
    {{{"W1AAA", "-18"}, {"W2BBB", "-04"}}},
    {{{"W1AAA", "-06"}, {"W2BBB", "-16"}}},
    {{{"W1AAA", "-11"}, {"W2BBB", "-06"}}},
  };
  std::vector<std::string> const msgs = {"W1AAA K5PO -10", "W2BBB K5PO -08"};
  ReportCompensation comp;
  std::vector<int16_t> timeline;
  for (std::size_t i = 0; i < seq.size (); ++i)
    {
      for (auto const& rp : seq[i].reports) comp.noteReport (rp.first, rp.second);
      auto d = comp.decide (true, msgs, {1, 2});
      comp.noteTransmitted (msgs, d.scale);
      std::vector<int16_t> period;
      renderOne ("sequence_tx" + std::to_string (i + 1), 2, 2, msgs, d.scale, &period);
      if (i) timeline.insert (timeline.end (), periodLen, 0);
      timeline.insert (timeline.end (), period.begin (), period.end ());
    }
  std::string error;
  if (!MultiStreamTx::writeWav16 ((outDir / "sequence.wav").string (), timeline, sr, &error))
    { std::cerr << error << "\n"; return 1; }
  return ok ? 0 : 1;
}
