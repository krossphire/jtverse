// alpha10 offline modulator test (M1/M4/M3). Drives Modulator directly; no audio device, no radio.
#include "Modulator/Modulator.hpp"
#include "jtverse/src/DummyLoadBench.hpp"
#include "jtverse/src/MultiStreamTx.hpp"
#include "commons.h"
#include "widgets/itoneAndicw.h"
#include <QCoreApplication>
#include <QDateTime>
#include <cstdio>
#include <vector>
#include <cmath>
#include <cstdint>

extern "C" { float gran_() { return 0.0f; } }
float gran () { return 0.0f; }

static int g_pass = 0, g_fail = 0;
static void check (bool ok, char const* what)
{
  if (ok) ++g_pass; else ++g_fail;
  std::printf ("%s %s\n", ok ? "[PASS]" : "[FAIL]", what);
}

static std::vector<int16_t> pull (Modulator& m, int frames)
{
  std::vector<int16_t> out (frames, 0);
  qint64 got = 0;
  while (got < frames)
    {
      qint64 n = m.read (reinterpret_cast<char*> (out.data () + got), (frames - got) * 2);
      if (n <= 0) break;
      got += n / 2;
    }
  out.resize (got);
  return out;
}

static int peak (std::vector<int16_t> const& v, size_t a = 0, size_t b = SIZE_MAX)
{
  int p = 0;
  for (size_t i = a; i < v.size () && i < b; ++i) p = std::max (p, std::abs (int (v[i])));
  return p;
}

int main (int argc, char** argv)
{
  QCoreApplication app (argc, argv);
  int const waveLen = int (sizeof (foxcom_.wave) / sizeof (foxcom_.wave[0]));

  // Two-tone buffer.
  auto tt = omnijt::generateTwoTone (1500.0, 1560.0, 0.5, -1.0, false);
  omnijt::MultiStreamTx::copyToFoxcomWave (tt, foxcom_.wave, waveLen);
  int const loopLen = std::min (int (tt.waveFloat.size ()), waveLen);
  omnijt::setTwoTonePlayback (true, loopLen);
  icw[0] = 0;

  {
    Modulator ref (48000, 15.0);
    ref.tune (true);
    ref.start ("FT8", 79, 1920.0, 1500.0, 0.0, nullptr, AudioDevice::Mono, true, false, 0.0, 15.0);
    auto a = pull (ref, 4800);
    Modulator m (48000, 15.0);
    m.tune (true);
    m.start ("FT8", 79, 1920.0, 1500.0, 0.0, nullptr, AudioDevice::Mono, true, false, 0.0, 15.0);
    auto b = pull (m, 2400);
    // GUI clears the global flag before the queued stop reaches the audio thread.
    omnijt::setTwoTonePlayback (false, 0);
    auto c = pull (m, 2400);
    bool same = a.size () == 4800 && b.size () == 2400 && c.size () == 2400;
    for (int i = 0; same && i < 2400; ++i) if (a[i] != b[i]) same = false;
    for (int i = 0; same && i < 2400; ++i) if (a[2400 + i] != c[i]) same = false;
    check (same, "M1: clearing the two-tone flag leaves an active modulator on the two-tone buffer");
    int pk = peak (c);
    check (pk < 30000, "M1: no full-scale single tone after the flag is cleared");
    std::printf ("   peak after flag clear: %d\n", pk);

    // M3: stop fades out over ~10 ms, then goes idle (silence).
    m.tune (false);
    auto d = pull (m, 4800);
    int first = peak (d, 0, 48);
    int tail = peak (d, 600, 4800);
    check (d.size () >= 480 && peak (d, d.size () - 4) <= 4 && tail == 0, "M3: two-tone stop ends in silence");
    check (first > 0, "M3: two-tone stop fades rather than cutting immediately");
    int maxStep = 0;
    for (size_t i = 1; i < d.size (); ++i) maxStep = std::max (maxStep, std::abs (int (d[i]) - int (d[i - 1])));
    std::printf ("   fade-out first-1ms peak %d, tail peak %d, max sample step %d\n", first, tail, maxStep);
    check (!m.isActive (), "M3: modulator idle after two-tone fade-out");
  }

  // Multi-stream sentinel waveform: a steady 1500 Hz tone at -1 dBFS as a stand-in.
  omnijt::setTwoTonePlayback (false, 0);
  for (int i = 0; i < waveLen; ++i) foxcom_.wave[i] = float (0.891 * std::sin (2.0 * M_PI * 1500.0 * i / 48000.0));
  itone[0] = 0;
  double const sentinel = omnijt::MultiStreamTx::kModulatorToneSpacingSentinel;

  // Normal start (m_ic == 0): synchronized start has silent frames first.
  std::vector<int16_t> normal;
  {
    Modulator m (48000, 15.0);
    m.start ("FT8", 79, 1920.0, 1500.0, sentinel, nullptr, AudioDevice::Mono, true, false, 0.0, 15.0);
    normal = pull (m, 48000);
  }

  // Late start: unsynchronized, started after the nominal delay.
  std::vector<int16_t> late;
  bool gotLate = false;
  for (int tries = 0; tries < 400 && !gotLate; ++tries)
    {
      qint64 ms = QDateTime::currentMSecsSinceEpoch () % 15000;
      if (ms < 700) { continue; }
      Modulator m (48000, 15.0);
      m.start ("FT8", 79, 1920.0, 1500.0, sentinel, nullptr, AudioDevice::Mono, false, false, 0.0, 15.0);
      late = pull (m, 4800);
      gotLate = true;
    }
  check (gotLate, "M3: rendered a late multi-stream start");
  int lateFirst = peak (late, 0, 24);
  int lateAfter = peak (late, 600, 4800);
  std::printf ("   late start peak first 0.5 ms %d, after fade %d\n", lateFirst, lateAfter);
  check (gotLate && lateFirst < lateAfter / 4, "M3: late multi-stream start ramps up from 0 (fade-in)");


  // alpha11: actual Modulator playback through a mid-TX replacement.
  {
    std::vector<float> before(foxcom_.wave, foxcom_.wave + 96000);
    omnijt::multiTxHandoff ().beginPeriod ();
    Modulator m (48000, 15.0);
    m.start ("FT8", 79, 1920.0, 1500.0, sentinel, nullptr, AudioDevice::Mono, false, false, 0.0, 15.0);
    auto a = pull (m, 2400);
    std::vector<float> nw (omnijt::MultiStreamTx::kFt8Samples);
    for (int i = 0; i < int (nw.size ()); ++i) nw[i] = float (0.445 * std::sin (2.0 * M_PI * 1800.0 * i / 48000.0));
    bool const wait = omnijt::multiTxHandoff ().publish (std::move (nw), true);
    auto b = pull (m, 1200);
    check (wait && omnijt::multiTxHandoff ().isSilentForRig () && peak (b, 480, 1200) <= 2,
           "alpha11: Modulator fades to silence and waits for the rig change");
    omnijt::multiTxHandoff ().releaseRigHold ();
    auto c = pull (m, 4800);
    int const pc = peak (c, 1000, 4800);
    check (pc > 12000 && pc < 15000, "alpha11: Modulator plays the replacement waveform after release");
    bool same = true;
    for (int i = 0; i < 96000; ++i) if (foxcom_.wave[i] != before[i]) { same = false; break; }
    check (same, "alpha11: Modulator test confirms foxcom_.wave was not rewritten");
    int maxStep = 0;
    std::vector<int16_t> all = a;
    all.insert (all.end (), b.begin (), b.end ());
    all.insert (all.end (), c.begin (), c.end ());
    for (size_t i = 3000; i < all.size (); ++i) maxStep = std::max (maxStep, std::abs (int (all[i]) - int (all[i - 1])));
    check (maxStep < 6500, "alpha11: Modulator transition has no click-sized jump");
    m.stop ();
    omnijt::multiTxHandoff ().beginPeriod ();
    Modulator n (48000, 15.0);
    n.start ("FT8", 79, 1920.0, 1500.0, sentinel, nullptr, AudioDevice::Mono, false, false, 0.0, 15.0);
    auto e = pull (n, 4800);
    check (peak (e, 1000, 4800) > 25000, "alpha11: next Modulator transmission returns to the original buffer");
    n.stop ();
  }

  // Review H1: FT8/FT4 Tune runs with toneSpacing -3 / -2 and itone[0] = 0.
  // Stopping two-tone must fade to silence and go idle, never fall into the
  // stock precomputed-wave branch at full scale.
  for (double spacing : {-3.0, -2.0})
    {
      auto tt2 = omnijt::generateTwoTone (1500.0, 1560.0, 0.5, -1.0, false);
      omnijt::MultiStreamTx::copyToFoxcomWave (tt2, foxcom_.wave, waveLen);
      int const ll = std::min (int (tt2.waveFloat.size ()), waveLen);
      omnijt::setTwoTonePlayback (true, ll);
      itone[0] = 0;
      icw[0] = 0;
      Modulator m (48000, 15.0);
      m.tune (true);
      m.start ("FT8", 79, 1920.0, 1500.0, spacing, nullptr, AudioDevice::Mono, true, false, 0.0, 15.0);
      // Run longer than 40 s so m_ic is past itone[249] if m_tuning were cleared.
      std::vector<int16_t> run;
      for (int k = 0; k < 45; ++k)
        {
          auto part = pull (m, 48000);
          run.insert (run.end (), part.begin (), part.end ());
        }
      int const runPeak = peak (run, 4800);
      m.tune (false);
      auto stop = pull (m, 9600);
      int const stopPeak = peak (stop);
      int const tail = peak (stop, 1000);
      int maxStep = 0;
      for (size_t i = 1; i < stop.size (); ++i) maxStep = std::max (maxStep, std::abs (int (stop[i]) - int (stop[i - 1])));
      std::printf ("   H1 stop samples %d last %d %d %d %d\n", int (stop.size ()), stop.size()>3?stop[stop.size()-4]:0, stop.size()>2?stop[stop.size()-3]:0, stop.size()>1?stop[stop.size()-2]:0, stop.size()>0?stop[stop.size()-1]:0);
      std::printf ("   H1 spacing %.1f: run peak %d, stop peak %d, tail peak %d, max step %d, active %d\n",
                   spacing, runPeak, stopPeak, tail, maxStep, int (m.isActive ()));
      char buf[160];
      std::snprintf (buf, sizeof buf, "review H1: two-tone stop at spacing %.1f ends in silence (no full-scale foxcom wave)", spacing);
      check (stop.size () >= 480 && peak (stop, stop.size () - 4) <= 4 && tail == 0 && stopPeak < 30000, buf);
      std::snprintf (buf, sizeof buf, "review H1: two-tone stop at spacing %.1f leaves the modulator idle", spacing);
      check (!m.isActive (), buf);
      std::snprintf (buf, sizeof buf, "review H1: two-tone during a 45 s run at spacing %.1f stays at the two-tone level", spacing);
      check (runPeak > 10000 && runPeak < 30000, buf);
      m.stop ();
    }
  omnijt::setTwoTonePlayback (false, 0);

  // Stock FT8 single-stream path (-3) late start: unchanged, no fade-in applied by alpha10.
  std::printf ("modulator tests: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
