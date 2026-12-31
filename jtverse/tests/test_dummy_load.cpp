// JTverse 0.1.0-alpha7 offline test suite: dummy-load bench extras.
#include "jtverse/src/DummyLoadBench.hpp"
#include "jtverse/src/MultiStreamTx.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
void genft8_ (char*, int*, int*, char*, char*, int*, int, int) {}
void gen_ft8wave_ (int*, int*, int*, float*, float*, float*, float*, float*, int*, int*) {}
void genft4_ (char*, int*, char*, char*, int*, int, int) {}
void gen_ft4wave_ (int*, int*, int*, float*, float*, float*, float*, int*, int*) {}
}

namespace {
int g_pass = 0, g_fail = 0;
void check (bool c, std::string const& m)
{
  std::cout << (c ? "  [PASS] " : "  [FAIL] ") << m << "\n";
  c ? ++g_pass : ++g_fail;
}

// Goertzel amplitude (dB relative to full scale) at freq f.
double goertzelDbfs (std::vector<int16_t> const& x, double f, double fs, std::size_t from, std::size_t to)
{
  double const w = 2.0 * M_PI * f / fs;
  double const c = 2.0 * std::cos (w);
  double s0 = 0, s1 = 0, s2 = 0;
  std::size_t n = 0;
  for (std::size_t i = from; i < to && i < x.size (); ++i, ++n)
    {
      s0 = double (x[i]) / 32768.0 + c * s1 - s2;
      s2 = s1; s1 = s0;
    }
  double const re = s1 - s2 * std::cos (w);
  double const im = s2 * std::sin (w);
  double const amp = 2.0 * std::sqrt (re * re + im * im) / double (n);
  return amp > 0 ? 20.0 * std::log10 (amp) : -300.0;
}
}

int main ()
{
  using namespace omnijt;
  std::cout << "=== JTverse 0.1.0-alpha7 dummy-load bench extras offline tests ===\n\n";

  std::cout << "-- bench attenuation\n";
  {
    BenchPowerState b;
    check (!b.active, "bench power inactive at construction (restart starts in normal mode)");
    int const normal = 35;                  // -3.5 dB normal
    int const applied = b.activate (normal);
    check (b.active, "bench power active after dummy-load on");
    check (applied == normal + 60, "bench attenuation = normal + 6.0 dB (slider units)");
    check (applied - normal >= kBenchExtraAttenDb * kSliderUnitsPerDb, "at least 6 dB more attenuation");
    b.noteSliderChanged (150);              // operator moves Pwr slider at the bench
    check (b.benchUnits == 150, "slider moves while in dummy-load change bench power");
    check (b.persistableUnits (150) == normal, "saved OutAttenuation stays the normal value while bench active");
    int const restored = b.deactivate ();
    check (restored == normal, "normal attenuation restored exactly on dummy-load off");
    check (!b.active, "bench power inactive after off");
    check (b.persistableUnits (restored) == normal, "saved value is the slider value in normal mode");

    BenchPowerState b2;
    check (b2.activate (420) == 450, "bench attenuation clamps at slider maximum (-45 dB)");
    check (b2.deactivate () == 420, "clamped case still restores normal exactly");
    BenchPowerState b3;
    b3.activate (100);
    check (b3.activate (999) == 160, "re-activating while active does not stack another 6 dB");
    // restart: a fresh state is inactive
    BenchPowerState fresh;
    check (!fresh.active && fresh.persistableUnits (77) == 77, "restart: bench state is not carried over");
  }

  std::cout << "-- stream selector\n";
  {
    check (clampStreamSelector (0) == 1 && clampStreamSelector (4) == 3 && clampStreamSelector (2) == 2,
           "selector clamped to 1..3");
    check (effectiveStreamCount (1, 3, 3) == 1, "selector 1 -> single-stream baseline");
    check (effectiveStreamCount (2, 3, 3) == 2, "selector 2, Max 3, 3 active -> 2");
    check (effectiveStreamCount (3, 2, 3) == 2, "Max QSOs caps selector");
    check (effectiveStreamCount (3, 3, 1) == 1, "active slots cap selector");
    check (effectiveStreamCount (3, 3, 2) == 2, "2 active slots -> 2");
    check (effectiveStreamCount (3, 3, 0) == 0, "no active slots -> 0 streams");
    check (effectiveStreamCount (9, 9, 9) == 3, "never more than 3 streams");
    check (effectiveStreamCount (3, 1, 1) == 1, "Max QSOs 1 -> 1 stream");
  }

  std::cout << "-- auto-off / gate\n";
  {
    TxGateState g;
    check (!g.dummyLoadTestMode, "restart: dummy-load mode OFF");
    g.dummyLoadTestMode = true;
    check (g.evaluate (3, false) == TxGateDecision::AllowMultiStream, "dummy-load on, Max 3 -> multi-stream allowed");
    MultiStreamTxResult bad;
    bad.ok = true; bad.numStreams = 2; bad.waveFloat = {0.1f, 1.0f};
    check (!g.checkBufferAndLatchClip (bad), "clipped buffer rejected");
    check (g.clipFallbackActive && !g.dummyLoadTestMode, "clip latch turns dummy-load mode off");
    g.dummyLoadTestMode = true;   // alpha7 UI cannot re-enable after latch; gate still blocks
    check (g.evaluate (3, false) == TxGateDecision::BlockedClipFallback, "clip latch keeps multi-stream blocked");
    TxGateState g2;
    check (g2.evaluate (3, false) == TxGateDecision::AllowMultiStream, "outside dummy-load, Max 3 on-air TX allowed");
    check (g2.evaluate (2, false) == TxGateDecision::AllowMultiStream, "outside dummy-load, Max 2 on-air TX allowed");
    check (g2.evaluate (4, false) == TxGateDecision::BlockedMultiStreamLock, "normal mode blocks more than 3 streams");
    check (g2.evaluate (2, true) == TxGateDecision::BlockedMultiStreamLock, "RX-only still blocks normal Max 2 TX");
    MultiStreamTxResult normalClip;
    normalClip.ok = true; normalClip.numStreams = 3; normalClip.waveFloat = {0.1f, -1.0f};
    check (!g2.checkBufferAndLatchClip (normalClip), "normal mode rejects clipped multi-stream buffer");
    check (g2.evaluate (3, false) == TxGateDecision::BlockedClipFallback
           && g2.evaluate (2, false) == TxGateDecision::BlockedClipFallback,
           "normal mode clip latches fallback for the session");
    check (g2.evaluate (1, false) == TxGateDecision::StockSingleStream,
           "normal mode clip fallback allows stock single stream");
  }

  std::cout << "-- WAV names and CSV\n";
  {
    // 2026-12-29 20:30:15 UTC
    int64_t const t = 1798576215;
    std::string const st = utcStampIso (t);
    check (std::regex_match (st, std::regex ("[0-9]{8}T[0-9]{6}Z")), "UTC stamp format YYYYMMDDTHHMMSSZ: " + st);
    std::string const n3 = dummyLoadWavName (t, 3, 12.0, false);
    check (n3 == "dl_" + st + "_3st_att-12dB.wav", "3-stream name: " + n3);
    std::string const n1 = dummyLoadWavName (t, 1, 6.5, false);
    check (n1 == "dl_" + st + "_1st_att-6.5dB.wav", "1-stream name with fractional dB: " + n1);
    std::string const nt = dummyLoadWavName (t, 2, 12.0, true);
    check (nt == "dl_" + st + "_2tone_att-12dB.wav", "two-tone name: " + nt);
    check (dummyLoadCsvHeader () == "utc,band,dial_hz,offsets_hz,streams,kind,peak_dbfs,per_stream_db,bench_att_db,clip_result",
           "CSV header columns");
    DummyLoadLogRow r;
    r.utcSec = t; r.band = "20m"; r.dialHz = 14074000; r.offsetsHz = {1500.0, 1560.0, 1620.0};
    r.streams = 3; r.kind = "fsk"; r.peakDbfs = -1.0; r.perStreamDb = -9.54; r.benchAttenDb = 12.0; r.clipResult = "ok";
    std::string const line = dummyLoadCsvLine (r);
    check (line == st + ",20m,14074000,1500.0;1560.0;1620.0,3,fsk,-1.00,-9.54,12.0,ok", "CSV fsk line: " + line);
    r.kind = "2tone"; r.streams = 2; r.offsetsHz = {1500.0, 1560.0}; r.perStreamDb = -6.02;
    std::string const l2 = dummyLoadCsvLine (r);
    check (l2 == st + ",20m,14074000,1500.0;1560.0,2,2tone,-1.00,-6.02,12.0,ok", "CSV two-tone line: " + l2);
    r.band = "a,b";
    check (dummyLoadCsvLine (r).find ("\"a,b\"") != std::string::npos, "CSV quotes fields containing commas");
  }

  std::cout << "-- two-tone\n";
  {
    auto tt = generateTwoTone (1500.0, 1560.0, 4.0, -1.0, true);
    check (tt.ok && tt.sampleRate == 48000, "two-tone generated at 48 kHz");
    int peak = 0, clips = 0;
    for (auto s : tt.wavePcm16)
      {
        int const a = std::abs (int (s));
        peak = std::max (peak, a);
        if (s >= 32767 || s <= -32768) ++clips;
      }
    double const peakDb = 20.0 * std::log10 (peak / 32768.0);
    char buf[64]; std::snprintf (buf, sizeof (buf), "two-tone peak %.3f dBFS within -1 +/- 0.1", peakDb);
    check (std::abs (peakDb + 1.0) <= 0.1, buf);
    check (clips == 0 && tt.clippedSamples == 0, "two-tone 0 clipped samples");

    // Analyse the steady middle (skip ramps).
    std::size_t const from = 4800, to = tt.wavePcm16.size () - 4800;
    double const t1 = goertzelDbfs (tt.wavePcm16, 1500.0, 48000.0, from, to);
    double const t2 = goertzelDbfs (tt.wavePcm16, 1560.0, 48000.0, from, to);
    std::snprintf (buf, sizeof (buf), "two tones present and equal: %.1f / %.1f dBFS", t1, t2);
    check (std::abs (t1 - t2) < 0.5 && t1 > -12.0, buf);
    double const ref = std::max (t1, t2);
    double worstImd = -300.0;
    for (double f : {1440.0, 1620.0, 1380.0, 1680.0})
      worstImd = std::max (worstImd, goertzelDbfs (tt.wavePcm16, f, 48000.0, from, to) - ref);
    double noise = -300.0;
    for (double f : {1200.0, 1300.0, 1800.0, 1900.0, 2100.0})
      noise = std::max (noise, goertzelDbfs (tt.wavePcm16, f, 48000.0, from, to) - ref);
    std::snprintf (buf, sizeof (buf), "3rd/5th-order products %.1f dBc vs nearby dither floor %.1f dBc", worstImd, noise);
    check (worstImd <= noise + 6.0 && worstImd < -80.0, buf);

    auto loop = generateTwoTone (1500.0, 1560.0, 0.5, -1.0, false);
    check (loop.waveFloat.size () == 24000, "playback loop is 0.5 s (24000 samples)");
    check (std::abs ((loop.waveFloat.front () - loop.waveFloat.back ()) - (loop.waveFloat[1] - loop.waveFloat[0])) < 0.005f, "loop seam is continuous (wrap step equals normal sample step)");
    std::string const wp = "/tmp/alpha7-tests/two_tone.wav";
    check (MultiStreamTx::writeWav16 (wp, tt.wavePcm16, 48000), "two-tone WAV written for inspection");
  }

  std::cout << "\nSummary: " << g_pass << " passed, " << g_fail << " failed\n";
  return g_fail ? 1 : 0;
}
