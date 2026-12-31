// JTverse alpha11 clear-spot placement tests.
#include "jtverse/src/ClearSpot.hpp"
#include <cstdio>
using namespace omnijt;
static int passed=0, failed=0;
static void check(bool ok, const char* n){ std::printf("%s %s\n", ok?"[PASS]":"[FAIL]", n); ok?++passed:++failed; }

static ClearSpotInput base(int streams)
{
  ClearSpotInput in;
  in.spectrumDb.assign(6827, 0.0f);
  in.streams = streams;
  in.spacingHz = 60.0;
  in.rxHz = 100.0;
  in.currentHz = 1500.0;
  return in;
}
static double in_bin(std::vector<float> const& s) { (void)s; return 1500.0/2048.0; }
static void bump(std::vector<float>& sp, double lo, double hi, float db)
{
  for (size_t i = 0; i < sp.size(); ++i)
    { double f = i * in_bin(sp); if (f >= lo && f <= hi) sp[i] = db; }
}
static void bump2(std::vector<float>& sp, double lo, double hi, float db){ bump(sp, lo, hi, db); }

static SpotPeriod quiet(){ SpotPeriod p; p.spectrumDb.assign(6827, 0.0f); return p; }
static SpotPeriod busyAt(double lo, double hi){ SpotPeriod p = quiet(); bump2(p.spectrumDb, lo, hi, 25.0f); return p; }

static double rnd0(){ return 0.0; }
struct Seq { std::vector<double> v; size_t i=0; double operator()(){ return v[(i++) % v.size()]; } };

int main()
{
  check(std::fabs(clearSpotClusterWidth(1, 60.0) - 50.0) < 1e-6, "cluster width 1 stream ~50 Hz");
  check(std::fabs(clearSpotClusterWidth(2, 60.0) - 110.0) < 1e-6, "cluster width 2 streams ~120 Hz");
  check(std::fabs(clearSpotClusterWidth(3, 60.0) - 170.0) < 1e-6, "cluster width 3 streams ~180 Hz");

  // Scoring / move when bad by decode overlap.
  {
    auto in = base(1);
    std::vector<SpotPeriod> h(3, quiet());
    h.back().decodes.push_back({1510.0, -5});
    ClearSpotState st;
    auto r = chooseClearSpot(in, h, st, 10000, true, rnd0);
    check(r.valid && r.moved, "single stream moves when a decode is within 25 Hz of it");
    check(r.chosenHz >= 200 && r.chosenHz + 50 <= 2800, "single stream stays inside 200-2800 Hz");
    check(r.reason.find("25 Hz") != std::string::npos, "reason: decoded signal within 25 Hz");
  }
  {
    auto in = base(3);
    std::vector<SpotPeriod> h(3, quiet());
    h.back().decodes.push_back({1625.0, -5});   // near 3rd stream at 1620
    ClearSpotState st;
    auto r = chooseClearSpot(in, h, st, 10000, true, rnd0);
    check(r.moved, "3-stream cluster moves when a decode overlaps its 3rd stream");
    check(r.chosenHz >= 200 && r.chosenHz + 170 <= 2800, "3-stream cluster stays inside 200-2800 Hz");
  }
  // Strong hysteresis: merely better spot never triggers a move.
  {
    auto in = base(1);
    std::vector<SpotPeriod> h(3, quiet());
    // mild energy at current spot, well below busy threshold; elsewhere perfectly quiet
    for (auto& p : h) bump2(p.spectrumDb, 1490, 1560, 6.0f);
    in.spectrumDb = h.back().spectrumDb;
    ClearSpotState st;
    auto r = chooseClearSpot(in, h, st, 10000, true, rnd0);
    check(r.valid && !r.moved && r.chosenHz == 1500.0, "hysteresis: a merely-better spot never triggers a move");
  }
  {
    auto in = base(1);
    std::vector<SpotPeriod> h(3, quiet());
    h[2] = busyAt(1450, 1560);   // busy only in 1 of last 3
    in.spectrumDb = h[2].spectrumDb;
    ClearSpotState st;
    auto r = chooseClearSpot(in, h, st, 10000, true, rnd0);
    check(!r.moved, "busy in only 1 of the last 3 periods: stay");
    h[1] = busyAt(1450, 1560);   // busy in 2 of last 3
    ClearSpotState st2;
    auto r2 = chooseClearSpot(in, h, st2, 10000, true, rnd0);
    check(r2.moved, "busy in 2 of the last 3 periods: move allowed");
    check(r2.reason.find("2 of the last 3") != std::string::npos, "reason: busy in 2 of last 3 periods");
  }
  // RX avoidance
  {
    auto in = base(1);
    in.rxHz = 800;
    std::vector<SpotPeriod> h(4, quiet());
    h.back().decodes.push_back({1500.0, -5});
    ClearSpotState st;
    auto r = chooseClearSpot(in, h, st, 10000, true, rnd0);
    check(r.moved && !(r.chosenHz + 50 > 790 && r.chosenHz < 860), "chosen spot avoids our RX frequency");
  }
  // Fake It
  {
    auto in = base(2);
    in.fakeIt = true; in.currentHz = 2300; in.fakeItAudioHz = 1800;
    std::vector<SpotPeriod> h(4, quiet());
    h.back().decodes.push_back({1800.0, -5});
    ClearSpotState st;
    auto r = chooseClearSpot(in, h, st, 10000, true, rnd0);
    double audio = r.chosenHz - 500;
    check(r.moved && audio >= 1500 && audio + 110 <= 2000, "Fake It: whole cluster stays within one XIT window");
  }
  // (a) random among acceptable spots, weighted toward better
  {
    auto in = base(1);
    std::vector<SpotPeriod> h(4, quiet());
    h.back().decodes.push_back({1500.0, -5});
    std::vector<double> picks;
    for (int k = 0; k < 10; ++k)
      {
        ClearSpotState st;
        Seq q{{k / 10.0 + 0.01}};
        auto r = chooseClearSpot(in, h, st, 10000, true, q);
        if (r.moved) picks.push_back(r.chosenHz);
      }
    std::sort(picks.begin(), picks.end());
    picks.erase(std::unique(picks.begin(), picks.end()), picks.end());
    check(picks.size() >= 3, "(a) different random draws choose different acceptable clear spots");
  }
  // (b) minimum dwell
  {
    auto in = base(1);
    std::vector<SpotPeriod> h(4, quiet());
    h[1] = busyAt(1450, 1560); h[2] = busyAt(1450, 1560);
    in.spectrumDb = h[2].spectrumDb;
    ClearSpotState st; st.placedByUs = true; st.placedUtc = 10000;
    auto r = chooseClearSpot(in, h, st, 10000 + 120, true, rnd0);
    check(!r.moved && r.reason.find("dwell") != std::string::npos, "(b) busy-only spot: no move within 5 min dwell");
    ClearSpotState st2; st2.placedByUs = true; st2.placedUtc = 10000;
    auto r2 = chooseClearSpot(in, h, st2, 10000 + 301, true, rnd0);
    check(r2.moved, "(b) busy-only spot: move allowed after 5 min");
    std::vector<SpotPeriod> h2 = h;
    h2.back().decodes.push_back({1500.0, -5});
    ClearSpotState st3; st3.placedByUs = true; st3.placedUtc = 10000;
    auto r3 = chooseClearSpot(in, h2, st3, 10000 + 60, true, rnd0);
    check(r3.moved, "(b) truly bad (decoded overlap) may move within dwell");
  }
  // (c) never move into a spot seen in last 4 periods
  {
    auto in = base(1);
    std::vector<SpotPeriod> h(4, quiet());
    h.back().decodes.push_back({1500.0, -5});
    // Opposite cycle (period index 2 of last 4) had a station at 800 Hz.
    h[1].decodes.push_back({800.0, -10});
    bool landed = false;
    for (int k = 0; k < 40; ++k)
      {
        ClearSpotState st;
        Seq q{{k / 40.0 + 0.005}};
        auto r = chooseClearSpot(in, h, st, 10000, true, q);
        if (r.moved && std::fabs(r.chosenHz - 800.0) <= 25.0 + 50.0) landed = true;
      }
    check(!landed, "(c) never lands where a signal was decoded in the last 4 periods (other cycle)");
    std::vector<SpotPeriod> h2(4, quiet());
    h2.back().decodes.push_back({1500.0, -5});
    h2[0] = busyAt(200, 2800);   // everything busy 4 periods ago
    ClearSpotState st;
    auto r = chooseClearSpot(in, h2, st, 10000, true, rnd0);
    check(!r.moved, "(c) spectrum energy seen in last 4 periods excludes candidates");
  }
  // (d) caps
  {
    auto in = base(1);
    std::vector<SpotPeriod> h(4, quiet());
    h.back().decodes.push_back({1500.0, -5});
    ClearSpotState st;
    auto r1 = chooseClearSpot(in, h, st, 10000, true, rnd0);
    check(r1.moved, "(d) first move at QSO end");
    in.currentHz = r1.chosenHz;
    // make new spot bad too
    h.back().decodes.push_back({in.currentHz, -5});
    auto r2 = chooseClearSpot(in, h, st, 10000 + 400, false, rnd0);
    check(!r2.moved && r2.reason.find("already moved") != std::string::npos, "(d) at most one move per QSO end");
    auto r3 = chooseClearSpot(in, h, st, 10000 + 400, true, rnd0);
    check(r3.moved, "(d) next QSO end opens a new move opportunity");
    in.currentHz = r3.chosenHz;
    h.back().decodes.push_back({in.currentHz, -5});
    auto r4 = chooseClearSpot(in, h, st, 10000 + 450, true, rnd0);
    // third move within 10 min allowed (limit 3), fourth blocked
    in.currentHz = r4.moved ? r4.chosenHz : in.currentHz;
    h.back().decodes.push_back({in.currentHz, -5});
    auto r5 = chooseClearSpot(in, h, st, 10000 + 500, true, rnd0);
    check(r4.moved && !r5.moved && r5.reason.find("10 minutes") != std::string::npos, "(d) at most 3 moves per 10 minutes");
    auto r6 = chooseClearSpot(in, h, st, 10000 + 601, true, rnd0);
    check(r6.moved, "(d) moves allowed again after the 10 minute window");
  }
  // Guards.
  {
    ClearSpotGuard g;
    check(clearSpotAllowed(g), "guard: allowed when idle and enabled");
    g.qsoInProgress = true; check(!clearSpotAllowed(g), "guard: no move mid-QSO"); g.qsoInProgress = false;
    g.holdTxFreq = true; check(!clearSpotAllowed(g), "guard: Hold Tx Freq blocks auto-move"); g.holdTxFreq = false;
    g.manualOverride = true; check(!clearSpotAllowed(g), "guard: manual Tx Freq change blocks auto-move"); g.manualOverride = false;
    g.enabled = false; check(!clearSpotAllowed(g), "guard: setting off means previous behavior"); g.enabled = true;
    g.transmitting = true; check(!clearSpotAllowed(g), "guard: no move while transmitting");
  }
  std::printf("clearspot tests: %d passed, %d failed\n", passed, failed);
  return failed ? 1 : 0;
}
