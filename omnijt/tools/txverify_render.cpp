// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// txverify: offline TX-audio verification renderer. Uses the real multi-stream
// synth (MultiStreamTx::generate) and the real Modulator playback hook
// (ModulatorHook::nextMultiStreamSample, late-swap handoff, late-start fade).
// Writes WAV files only; never opens a radio or audio device.
//
// usage: txverify_render <output-dir>

#include "omnijt/MultiStreamTx.hpp"
#include "omnijt/ModulatorHook.hpp"
#include "omnijt/Slot3Level.hpp"
#include "omnijt/ReportCompensation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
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

constexpr int kSr = 48000;
constexpr double kSentinel = MultiStreamTx::kModulatorToneSpacingSentinel;

double db (double x) { return x > 0.0 ? 20.0 * std::log10 (x) : -200.0; }

struct Stream { std::string msg; double hz; };

struct Gen
{
  MultiStreamTxResult r;
  std::vector<float> fox;   // foxcom_.wave image
};

Gen gen (std::vector<Stream> const& s, TxMode mode, int maxQsos, int divisor,
         std::vector<double> scales, uint64_t seed)
{
  MultiStreamTxConfig cfg;
  cfg.mode = mode;
  cfg.maxQsos = maxQsos;
  cfg.levelDivisor = divisor;
  cfg.streamScales = scales;
  cfg.ditherSeed = seed;
  cfg.txUnlockSetting = true;
  std::vector<StreamSpec> specs;
  for (auto const& x : s) specs.push_back ({x.msg, x.hz});
  Gen g;
  g.r = MultiStreamTx::generate (specs, cfg);
  if (!g.r.ok) { std::cerr << "generate failed: " << g.r.error << "\n"; std::exit (1); }
  g.fox.assign (std::size_t (kSr) * 15, 0.0f);
  MultiStreamTx::copyToFoxcomWave (g.r, g.fox.data (), g.fox.size ());
  return g;
}

// Play a waveform through the Modulator hook exactly as Modulator::readData does
// on the multi-stream sentinel path. startIc > 0 models a late start.
struct Swap { unsigned atIc; std::vector<float> wave; bool rigHold; unsigned holdSamples; };

std::vector<int16_t> play (Gen const& g, unsigned startIc, std::vector<Swap> const& swaps = {})
{
  auto& h = multiTxHandoff ();
  h.beginPeriod ();
  h.publish (std::vector<float> (g.r.waveFloat), false);
  ModulatorHook hook;
  hook.onStart (false, kSentinel, kSr, startIc);
  std::vector<int16_t> out;
  unsigned const n = static_cast<unsigned> (g.r.waveFloat.size ());
  std::size_t next = 0;
  for (unsigned ic = startIc; ic < n; ++ic)
    {
      while (next < swaps.size () && swaps[next].atIc == ic)
        {
          h.publish (std::vector<float> (swaps[next].wave), swaps[next].rigHold);
          ++next;
        }
      for (auto const& s : swaps)
        if (s.rigHold && ic == s.atIc + s.holdSamples) h.releaseRigHold ();
      out.push_back (hook.nextMultiStreamSample (ic, g.fox.data (), static_cast<int64_t> (g.fox.size ())));
    }
  hook.onClose ();
  h.endPeriod ();
  return out;
}

std::vector<int16_t> periodize (std::vector<int16_t> const& wave, double delaySec, double periodSec,
                                unsigned startIc = 0)
{
  std::vector<int16_t> p (static_cast<std::size_t> (std::llround (periodSec * kSr)), 0);
  std::size_t const d = static_cast<std::size_t> (std::llround (delaySec * kSr)) + startIc;
  for (std::size_t i = 0; i < wave.size () && d + i < p.size (); ++i) p[d + i] = wave[i];
  return p;
}

// 4:1 decimation 48k -> 12k with the library's windowed-sinc filter.
std::vector<int16_t> to12k (std::vector<int16_t> const& p48)
{
  std::vector<float> f (p48.size ());
  for (std::size_t i = 0; i < p48.size (); ++i) f[i] = static_cast<float> (p48[i] / 32768.0);
  double const secs = static_cast<double> (p48.size ()) / kSr;
  return MultiStreamTx::downsample48kTo12kPcm16 (f, 0.0, secs);
}

std::ofstream manifest;
std::ofstream streamsCsv;

void emit (fs::path const& dir, std::string const& name, std::vector<int16_t> const& p48,
           std::string const& mode, std::vector<Stream> const& s, std::vector<double> const& amps,
           int maxQsos, int divisor, std::string const& group, bool decode = true)
{
  std::string err;
  MultiStreamTx::writeWav16 ((dir / (name + "_48k.wav")).string (), p48, kSr, &err);
  auto p12 = to12k (p48);
  MultiStreamTx::writeWav16 ((dir / (name + "_12k.wav")).string (), p12, 12000, &err);
  double peak = 0.0; int clipped = 0;
  for (auto v : p48)
    {
      peak = std::max (peak, std::abs (static_cast<int> (v)) / 32768.0);
      if (v >= 32767 || v <= -32768) ++clipped;
    }
  manifest << name << "," << group << "," << mode << "," << s.size () << "," << maxQsos << "," << divisor << ","
           << std::fixed << std::setprecision (7) << peak << "," << db (peak) << "," << clipped << ","
           << (decode ? 1 : 0) << "\n";
  for (std::size_t i = 0; i < s.size (); ++i)
    streamsCsv << name << "," << i << "," << s[i].msg << "," << s[i].hz << ","
               << std::setprecision (8) << amps[i] << "," << db (amps[i]) << "\n";
  std::cout << name << " peak=" << peak << " clipped=" << clipped << "\n";
}

std::vector<double> ampsOf (MultiStreamTxResult const& r, std::vector<double> const& scales)
{
  std::vector<double> a;
  double sum = 0.0;
  for (double s : scales) sum += s;
  for (std::size_t i = 0; i < r.numStreams; ++i)
    {
      double sc = 1.0;
      if (scales.size () == static_cast<std::size_t> (r.numStreams))
        {
          sc = scales[i] > 0.0 ? scales[i] : 1.0;
          if (sum > r.numStreams) sc *= r.numStreams / sum;
        }
      a.push_back (r.perStreamGain * sc);
    }
  return a;
}

} // namespace

int main (int argc, char** argv)
{
  if (argc < 2) { std::cerr << "usage: txverify_render <output-dir>\n"; return 2; }
  fs::path dir = argv[1];
  fs::create_directories (dir);
  manifest.open (dir / "manifest.csv");
  manifest << "case,group,mode,streams,maxQsos,divisor,peak,peak_dbfs,clipped,decode\n";
  streamsCsv.open (dir / "streams.csv");
  streamsCsv << "case,idx,message,freq_hz,amp,amp_dbfs\n";

  std::vector<std::string> const M = {"K1ABC K5PO EM26", "W9XYZ K5PO -12", "DL1AA K5PO RR73"};
  auto cluster = [&] (int n, double base, double spacing) {
    std::vector<Stream> s;
    for (int i = 0; i < n; ++i) s.push_back ({M[i], base + spacing * i});
    return s;
  };
  uint64_t seed = 0x5A17C0FFEE1234ULL;

  auto simple = [&] (std::string name, std::string group, TxMode mode, int n, int maxQ, int div,
                     std::vector<double> scales, double base, double spacing) {
    auto s = cluster (n, base, spacing);
    auto g = gen (s, mode, maxQ, div, scales, seed++);
    bool ft4 = mode == TxMode::FT4;
    auto w = play (g, 0);
    auto p = periodize (w, ft4 ? 0.3 : 0.5, ft4 ? 7.5 : 15.0);
    emit (dir, name, p, ft4 ? "FT4" : "FT8", s, ampsOf (g.r, scales), maxQ, div, group);
    return g;
  };

  // Even levels
  simple ("ft8_1stream_even", "even", TxMode::FT8, 1, 1, 0, {}, 1000, 60);
  simple ("ft8_2stream_even", "even", TxMode::FT8, 2, 2, 0, {}, 1000, 60);
  simple ("ft8_3stream_even", "even", TxMode::FT8, 3, 3, 0, {}, 1000, 60);
  // Single stream at each multi-stream per-stream level (decode reference)
  simple ("ft8_1stream_max2level", "ref", TxMode::FT8, 1, 2, 0, {}, 1000, 60);
  simple ("ft8_1stream_max3level", "ref", TxMode::FT8, 1, 3, 0, {}, 1000, 60);
  // Slot 3 on demand
  simple ("ft8_slot3od_2streams_div2", "slot3", TxMode::FT8, 2, 3, 2, {}, 1000, 60);
  simple ("ft8_slot3od_2streams_div3_hold", "slot3", TxMode::FT8, 2, 3, 3, {}, 1000, 60);
  simple ("ft8_slot3od_3streams_div3", "slot3", TxMode::FT8, 3, 3, 3, {}, 1000, 60);

  // Compensation, scales from the real ReportCompensation logic
  struct CC { std::string name; int n; std::vector<Stream> s; std::vector<std::pair<std::string,std::string>> rep; std::string weak; };
  std::vector<CC> ccs = {
    {"comp2_weak_low", 2, {{"W1AAA K5PO -18", 1000}, {"W2BBB K5PO -04", 1060}}, {{"W1AAA","-18"},{"W2BBB","-04"}}, "W1AAA"},
    {"comp2_weak_high", 2, {{"W2BBB K5PO -04", 1000}, {"W1AAA K5PO -18", 1060}}, {{"W1AAA","-18"},{"W2BBB","-04"}}, "W1AAA"},
    {"comp3_weak_low", 3, {{"W1AAA K5PO -20", 1000}, {"W2BBB K5PO -04", 1060}, {"W3CCC K5PO -06", 1120}}, {{"W1AAA","-20"},{"W2BBB","-04"},{"W3CCC","-06"}}, "W1AAA"},
    {"comp3_weak_high", 3, {{"W2BBB K5PO -04", 1000}, {"W3CCC K5PO -06", 1060}, {"W1AAA K5PO -20", 1120}}, {{"W1AAA","-20"},{"W2BBB","-04"},{"W3CCC","-06"}}, "W1AAA"},
  };
  for (auto const& c : ccs)
    {
      std::vector<std::string> msgs;
      for (auto const& x : c.s) msgs.push_back (x.msg);
      for (int stage = 0; stage < 3; ++stage)
        {
          std::vector<double> scales (c.n, 1.0);
          std::string tag = "_even";
          if (stage >= 1)
            {
              ReportCompensation comp;
              for (auto const& rp : c.rep)
                {
                  DecodedInput di; di.fromCall = rp.first; di.toCall = "K5PO";
                  di.kind = MessageKind::Report; di.report = rp.second;
                  comp.noteDecode (di, "K5PO");
                }
              auto d = comp.decide (true, msgs, {});
              if (stage == 2)
                {
                  comp.noteTransmitted (msgs, d.scale);
                  DecodedInput rep; rep.fromCall = c.weak; rep.toCall = "K5PO";
                  rep.kind = MessageKind::Report; rep.report = c.rep[0].second;
                  comp.noteDecode (rep, "K5PO");
                  d = comp.decide (true, msgs, {});
                  tag = "_3db";
                }
              else tag = "_1p5db";
              scales = d.scale;
            }
          auto g = gen (c.s, TxMode::FT8, c.n, c.n, scales, seed++);
          auto p = periodize (play (g, 0), 0.5, 15.0);
          emit (dir, c.name + tag, p, "FT8", c.s, ampsOf (g.r, scales), c.n, c.n, "comp");
          std::cout << "   scales:"; for (double x : scales) std::cout << " " << x; std::cout << "\n";
        }
    }

  // Tightest clear-spot spacing: FT8 60 Hz (default), plus 3 streams placed at 1500 cluster
  simple ("ft8_3stream_tight60", "tight", TxMode::FT8, 3, 3, 0, {}, 1500, 60);
  // FT4
  simple ("ft4_1stream_even", "ft4", TxMode::FT4, 1, 1, 0, {}, 1000, 100);
  simple ("ft4_2stream_even", "ft4", TxMode::FT4, 2, 2, 0, {}, 1000, 100);
  simple ("ft4_1stream_max2level", "ft4", TxMode::FT4, 1, 2, 0, {}, 1000, 100);

  // Forced 2->3->2 slot-3 sequence through the playback hook, TX/RX alternating
  {
    std::vector<std::pair<int,int>> steps; // filled by schedule
    Slot3LevelSchedule sched;
    std::vector<int> counts = {2, 3, 3, 2, 2, 2, 2};
    std::vector<int16_t> timeline;
    std::ofstream seq (dir / "seq_slot3_periods.csv");
    seq << "tx,start_sample_48k,streams,divisor,reason\n";
    for (std::size_t p = 0; p < counts.size (); ++p)
      {
        int div = sched.decideAtPeriodStart (true, 3, counts[p]);
        auto s = cluster (counts[p], 1000, 60);
        auto g = gen (s, TxMode::FT8, 3, div, {}, seed++);
        auto per = periodize (play (g, 0), 0.5, 15.0);
        if (p) timeline.insert (timeline.end (), std::size_t (kSr) * 15, 0);
        seq << p + 1 << "," << timeline.size () << "," << counts[p] << "," << div << ","
            << (sched.reason ().empty () ? "none" : sched.reason ()) << "\n";
        timeline.insert (timeline.end (), per.begin (), per.end ());
        emit (dir, "seq_slot3_tx" + std::to_string (p + 1), per, "FT8", s, ampsOf (g.r, {}), 3, div, "seq", true);
      }
    std::string err;
    MultiStreamTx::writeWav16 ((dir / "seq_slot3_timeline_48k.wav").string (), timeline, kSr, &err);
  }

  // Compensation weight change across boundaries
  {
    struct Seq { std::vector<std::pair<std::string, std::string>> reports; };
    std::vector<Seq> sq = { {{}}, {{{"W1AAA","-18"},{"W2BBB","-04"}}}, {{{"W1AAA","-06"},{"W2BBB","-16"}}}, {{{"W1AAA","-11"},{"W2BBB","-06"}}} };
    std::vector<Stream> s = {{"W1AAA K5PO -10", 1000}, {"W2BBB K5PO -08", 1060}};
    std::vector<std::string> msgs = {s[0].msg, s[1].msg};
    ReportCompensation comp;
    std::vector<int16_t> timeline;
    std::ofstream seq (dir / "seq_comp_periods.csv");
    seq << "tx,start_sample_48k,scales\n";
    for (std::size_t i = 0; i < sq.size (); ++i)
      {
        for (auto const& rp : sq[i].reports) comp.noteReport (rp.first, rp.second);
        auto d = comp.decide (true, msgs, {1, 2});
        comp.noteTransmitted (msgs, d.scale);
        auto g = gen (s, TxMode::FT8, 2, 2, d.scale, seed++);
        auto per = periodize (play (g, 0), 0.5, 15.0);
        if (i) timeline.insert (timeline.end (), std::size_t (kSr) * 15, 0);
        seq << i + 1 << "," << timeline.size () << ",";
        for (double x : d.scale) seq << x << " ";
        seq << "\n";
        timeline.insert (timeline.end (), per.begin (), per.end ());
        emit (dir, "seq_comp_tx" + std::to_string (i + 1), per, "FT8", s, ampsOf (g.r, d.scale), 2, 2, "seq");
      }
    std::string err;
    MultiStreamTx::writeWav16 ((dir / "seq_comp_timeline_48k.wav").string (), timeline, kSr, &err);
  }

  // Late swap: 2-stream waveform playing, replaced at 1.0 s into the waveform by a
  // 3-stream waveform (no rig change), and a swap with rig hold (silent gap).
  {
    auto s2 = cluster (2, 1000, 60);
    auto s3 = cluster (3, 1000, 60);
    auto g2 = gen (s2, TxMode::FT8, 3, 3, {}, seed++);
    auto g3 = gen (s3, TxMode::FT8, 3, 3, {}, seed++);
    unsigned const at = kSr * 1;   // 1.0 s into waveform = 1.5 s into period
    {
      auto w = play (g2, 0, {{at, g3.r.waveFloat, false, 0}});
      emit (dir, "lateswap_2to3", periodize (w, 0.5, 15.0), "FT8", s3, ampsOf (g3.r, {}), 3, 3, "swap");
      std::ofstream f (dir / "lateswap_2to3_events.csv");
      f << "swap_sample_48k\n" << (kSr / 2 + at) << "\n";
    }
    {
      auto w = play (g2, 0, {{at, g3.r.waveFloat, true, kSr / 20}});   // 50 ms rig hold
      emit (dir, "lateswap_2to3_righold", periodize (w, 0.5, 15.0), "FT8", s3, ampsOf (g3.r, {}), 3, 3, "swap");
    }
    // Late start: audio begins 1.0 s into the period late (ic = 0.5 s into waveform)
    {
      unsigned const ic0 = kSr / 2;
      auto w = play (g3, ic0);
      emit (dir, "latestart_3stream", periodize (w, 0.5, 15.0, ic0), "FT8", s3, ampsOf (g3.r, {}), 3, 3, "swap");
    }
    // Reference: normal 3-stream start, for comparing decode
    {
      auto w = play (g3, 0);
      emit (dir, "normalstart_3stream", periodize (w, 0.5, 15.0), "FT8", s3, ampsOf (g3.r, {}), 3, 3, "swap");
    }
  }
    // Isolated single-stream references (each message alone at 1000 Hz, full level)
  // for the linear-superposition residual analysis.
  {
    std::vector<std::pair<std::string, TxMode>> refs = {
      {"K1ABC K5PO EM26", TxMode::FT8}, {"W9XYZ K5PO -12", TxMode::FT8}, {"DL1AA K5PO RR73", TxMode::FT8},
      {"W1AAA K5PO -18", TxMode::FT8}, {"W1AAA K5PO -20", TxMode::FT8}, {"W2BBB K5PO -04", TxMode::FT8}, {"W3CCC K5PO -06", TxMode::FT8},
      {"W1AAA K5PO -10", TxMode::FT8}, {"W2BBB K5PO -08", TxMode::FT8},
      {"K1ABC K5PO EM26", TxMode::FT4}, {"W9XYZ K5PO -12", TxMode::FT4}};
    int k = 0;
    std::ofstream refcsv (dir / "refs.csv");
    refcsv << "ref,mode,message,freq_hz\n";
    std::vector<double> hzlist = {1000.0, 1060.0, 1120.0, 1500.0, 1560.0, 1620.0, 1100.0};
    std::vector<std::pair<std::string, TxMode>> refs2;
    std::vector<double> refhzs;
    for (auto const& rf : refs) for (double h : hzlist) { if (rf.second == TxMode::FT4 && !(h == 1000.0 || h == 1100.0)) continue; if (rf.second == TxMode::FT8 && h == 1100.0) continue; refs2.push_back(rf); refhzs.push_back(h); }
    refs = refs2;
    std::vector<double> const refhzv = refhzs;
    for (auto const& rf : refs)
      {
        double rfhz = refhzv[k];
        bool ft4 = rf.second == TxMode::FT4;
        std::vector<Stream> s = {{rf.first, rfhz}};
        auto g = gen (s, rf.second, 1, 0, {}, seed++);
        auto p = periodize (play (g, 0), ft4 ? 0.3 : 0.5, ft4 ? 7.5 : 15.0);
        std::string nm = std::string ("ref_") + (ft4 ? "ft4_" : "ft8_") + std::to_string (k++);
        refcsv << nm << "," << (ft4 ? "FT4" : "FT8") << "," << rf.first << "," << rfhz << "\n";
        emit (dir, nm, p, ft4 ? "FT4" : "FT8", s, ampsOf (g.r, {}), 1, 0, "ref", false);
        std::cout << "   " << nm << " = " << rf.first << "\n";
      }
  }
    // Lone-stream references for every message at the Max 2 and Max 3 per-stream levels
  // (noise-test references matched by message and level).
  {
    std::vector<std::pair<std::string, TxMode>> msgs = {
      {"K1ABC K5PO EM26", TxMode::FT8}, {"W9XYZ K5PO -12", TxMode::FT8}, {"DL1AA K5PO RR73", TxMode::FT8},
      {"W1AAA K5PO -18", TxMode::FT8}, {"W1AAA K5PO -20", TxMode::FT8}, {"W2BBB K5PO -04", TxMode::FT8},
      {"W3CCC K5PO -06", TxMode::FT8}, {"W1AAA K5PO -10", TxMode::FT8}, {"W2BBB K5PO -08", TxMode::FT8},
      {"K1ABC K5PO EM26", TxMode::FT4}, {"W9XYZ K5PO -12", TxMode::FT4}};
    std::ofstream mc (dir / "msgrefs.csv");
    mc << "ref,mode,message,maxQsos\n";
    int k = 0;
    for (auto const& mm : msgs) for (int mq : {2, 3})
      {
        if (mm.second == TxMode::FT4 && mq == 3) continue;
        bool ft4 = mm.second == TxMode::FT4;
        std::vector<Stream> s = {{mm.first, 1000.0}};
        auto g = gen (s, mm.second, mq, 0, {}, seed++);
        auto p = periodize (play (g, 0), ft4 ? 0.3 : 0.5, ft4 ? 7.5 : 15.0);
        std::string nm = "msgref_" + std::to_string (k++);
        emit (dir, nm, p, ft4 ? "FT4" : "FT8", s, ampsOf (g.r, {}), mq, 0, "msgref", true);
        mc << nm << "," << (ft4 ? "FT4" : "FT8") << "," << mm.first << "," << mq << "\n";
      }
  }
  // FT4 at Max 3. Appended so the dither seeds of all earlier cases stay unchanged.
  {
    auto s = cluster (3, 1000, 100);
    auto g = gen (s, TxMode::FT4, 3, 0, {}, 0x0F74A30000000003ULL);
    emit (dir, "ft4_3stream_even", periodize (play (g, 0), 0.3, 7.5), "FT4", s, ampsOf (g.r, {}), 3, 0, "ft4");
    std::ofstream rc (dir / "refs.csv", std::ios::app);
    struct R { std::string msg; double hz; };
    int i = 0;
    for (auto const& rf : std::vector<R> {{M[2], 1200.0}})
      {
        std::vector<Stream> one = {{rf.msg, rf.hz}};
        auto gr = gen (one, TxMode::FT4, 1, 0, {}, 0x0F74A30000000100ULL + i);
        std::string nm = "ref_ft4_extra" + std::to_string (i++);
        rc << nm << ",FT4," << rf.msg << "," << rf.hz << "\n";
        emit (dir, nm, periodize (play (gr, 0), 0.3, 7.5), "FT4", one, ampsOf (gr.r, {}), 1, 0, "ref", false);
      }
  }
  return 0;
}
