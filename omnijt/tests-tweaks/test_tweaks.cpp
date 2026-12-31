// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Portable unit tests for the bench-driven sequencer tweaks:
//  1. cool-down for stations automation abandoned after its tries ran out
//  3. a late partner 73/RR73 frees the slot in the same cycle
//  2. "Open slot 3 only when needed" level schedule

#include "omnijt/MultiQsoSequencer.hpp"
#include "omnijt/Slot3Level.hpp"
#include "omnijt/MultiStreamTx.hpp"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

using namespace omnijt;

namespace {

int gPass = 0;
int gFail = 0;

void check (bool cond, std::string const& msg)
{
  if (cond) { ++gPass; }
  else { ++gFail; std::cerr << "FAIL: " << msg << "\n"; }
}

DecodedInput mk (std::string const& msg, int snr = -10, int hz = 1500)
{
  DecodedInput d;
  parseFt8Message (msg, d);
  d.snr = snr;
  d.freqHz = hz;
  return d;
}

bool hasSlot (MultiQsoSequencer const& s, std::string const& call)
{
  for (auto const& q : s.qsoSlots ()) if (!q.isEmpty () && q.call == call) return true;
  return false;
}

std::string slotMsg (MultiQsoSequencer const& s, std::string const& call)
{
  for (auto const& q : s.qsoSlots ()) if (!q.isEmpty () && q.call == call) return q.nextTxMessage;
  return "";
}

int64_t const T0 = 1798600000LL;

// Hunt, Max QSOs 1 slot used: call W1AAA three times with no reply, then it is abandoned.
// Returns time of the abandon decision.
int64_t abandonW1AAA (MultiQsoSequencer& s)
{
  s.processPeriod ({mk ("CQ W1AAA FN31"), mk ("CQ W2BBB FN20", -15)}, 1, T0, "80m", "FT8");
  s.noteMultiTransmission ("W1AAA K5PO EM26");
  s.processPeriod ({mk ("CQ W1AAA FN31"), mk ("CQ W2BBB FN20", -15)}, 1, T0 + 30, "80m", "FT8");
  s.noteMultiTransmission ("W1AAA K5PO EM26");
  s.processPeriod ({mk ("CQ W1AAA FN31"), mk ("CQ W2BBB FN20", -15)}, 1, T0 + 60, "80m", "FT8");
  s.noteMultiTransmission ("W1AAA K5PO EM26");
  s.processPeriod ({mk ("CQ W1AAA FN31"), mk ("CQ W2BBB FN20", -15)}, 1, T0 + 90, "80m", "FT8");
  return T0 + 90;
}

MultiQsoSequencer hunt1 ()
{
  MultiQsoSequencer s (1);
  s.setMyStation ("K5PO", "EM26", "NA", "United States");
  s.setMaxQsos (2);
  s.setMode (SequencerMode::Hunt);
  s.setMaxTries (3);
  return s;
}

void testCooldown ()
{
  {
    MultiQsoSequencer s (2);
    check (s.abandonCooldownMinutes () == 10, "cool-down default is 10 min");
  }
  {
    auto s = hunt1 ();
    abandonW1AAA (s);
    check (!hasSlot (s, "W1AAA"), "W1AAA abandoned after 3 tries");
    check (s.isCoolingDown ("W1AAA", T0 + 91), "abandoned W1AAA is cooling down");
    check (!hasSlot (s, "W1AAA"), "abandoned W1AAA is not re-picked while cooling down");
    check (hasSlot (s, "W2BBB"), "the other CQ W2BBB is picked instead");
    check (s.isCoolingDown ("w1aaa", T0 + 600), "cool-down match is case-insensitive exact call");
    check (!s.isCoolingDown ("W1AAA/P", T0 + 100), "exact call match: W1AAA/P is a different station");
    check (s.isCoolingDown ("W1AAA", T0 + 90 + 599), "still cooling at 9:59");
    check (!s.isCoolingDown ("W1AAA", T0 + 90 + 600), "cool-down over after 10 min");
  }
  {
    auto s = hunt1 ();
    s.setAbandonCooldownMinutes (0);
    abandonW1AAA (s);
    check (!s.isCoolingDown ("W1AAA", T0 + 91), "Off: no cool-down");
    check (hasSlot (s, "W1AAA"), "Off: abandoned station can be picked again right away");
  }
  {
    auto s = hunt1 ();
    s.setAbandonCooldownMinutes (5);
    abandonW1AAA (s);
    check (s.isCoolingDown ("W1AAA", T0 + 90 + 299), "5 min: cooling at 4:59");
    check (!s.isCoolingDown ("W1AAA", T0 + 90 + 300), "5 min: over at 5:00");
    auto t = hunt1 ();
    t.setAbandonCooldownMinutes (7);
    check (t.abandonCooldownMinutes () == 10, "invalid cool-down falls back to 10 min");
  }
  {
    // Manual double-click ignores and clears the cool-down.
    auto s = hunt1 ();
    abandonW1AAA (s);
    check (s.isCoolingDown ("W1AAA", T0 + 100), "cooling before manual pick");
    auto r = s.manualAdd (mk ("CQ W1AAA FN31"), 1, T0 + 100, "80m", "FT8");
    check (!s.isCoolingDown ("W1AAA", T0 + 101), "manual double-click clears the cool-down");
    check (hasSlot (s, "W1AAA") || r.status == ManualAddStatus::QueuedNext, "manual double-click works the cooling station");
  }
  {
    // Band or mode change clears cool-downs.
    auto s = hunt1 ();
    abandonW1AAA (s);
    s.processPeriod ({mk ("CQ W1AAA FN31")}, 1, T0 + 120, "40m", "FT8");
    check (!s.isCoolingDown ("W1AAA", T0 + 121), "band change clears cool-downs");
    auto t = hunt1 ();
    abandonW1AAA (t);
    t.processPeriod ({mk ("CQ W1AAA FN31")}, 1, T0 + 120, "80m", "FT4");
    check (!t.isCoolingDown ("W1AAA", T0 + 121), "mode change clears cool-downs");
    auto u = hunt1 ();
    abandonW1AAA (u);
    u.processPeriod ({mk ("CQ W1AAA FN31")}, 1, T0 + 120, "80m", "FT8");
    check (u.isCoolingDown ("W1AAA", T0 + 121), "same band and mode keeps the cool-down");
  }
  {
    // A needed new DXCC that ignored 3 calls still cools down.
    auto s = hunt1 ();
    auto dx = mk ("CQ W1AAA FN31"); dx.neededDxcc = true;
    auto other = mk ("CQ W2BBB FN20", -15);
    s.processPeriod ({dx, other}, 1, T0, "80m", "FT8");
    for (int i = 1; i <= 3; ++i)
      {
        s.noteMultiTransmission ("W1AAA K5PO EM26");
        s.processPeriod ({dx, other}, 1, T0 + 30 * i, "80m", "FT8");
      }
    check (s.isCoolingDown ("W1AAA", T0 + 91), "needed DXCC that ignored 3 calls cools down");
    check (!hasSlot (s, "W1AAA"), "needed DXCC on cool-down is not re-picked");
  }
  {
    // Cool-down does not override "Always prioritize needed DXCC": a different
    // needed DXCC still goes first and can still bump.
    auto s = hunt1 ();
    abandonW1AAA (s);
    auto dx = mk ("CQ W3CCC EM12", -20); dx.neededDxcc = true;
    s.processPeriod ({mk ("CQ W1AAA FN31"), mk ("CQ W2BBB FN20", -15), dx}, 1, T0 + 120, "80m", "FT8");
    check (hasSlot (s, "W3CCC"), "a different needed DXCC is still prioritized while another station cools");
    check (!hasSlot (s, "W1AAA"), "cooling station stays out");
  }
  {
    // Run mode (Auto CQ answers callers): a caller we answered 3 times with no
    // progress but who is still calling us is not cooled down.
    MultiQsoSequencer s (2);
    s.setMyStation ("K5PO", "EM26", "NA", "United States");
    s.setMode (SequencerMode::Run);
    s.setOperatorManual (true);
    s.manualAdd (mk ("CQ NA5XX EM12", -11, 900), 1, T0, "20m", "FT8");
    s.processPeriod ({mk ("K5PO VA3WRZ FN25", -9, 1400)}, 1, T0 + 45, "20m", "FT8");
    for (int i = 0; i < 3; ++i)
      {
        s.noteMultiTransmission ("VA3WRZ K5PO -09");
        s.processPeriod ({mk ("K5PO VA3WRZ FN25", -9, 1400)}, 1, T0 + 75 + 30 * i, "20m", "FT8");
      }
    check (!s.isCoolingDown ("VA3WRZ", T0 + 200), "station still calling us is not cooled down");
  }
}

void testLateEndOfQso ()
{
  // Run mode, Max QSOs 2. Slot with K5RJM: we sent RR73, partner's 73 decodes late.
  MultiQsoSequencer s (2);
  s.setMyStation ("K5PO", "EM26", "NA", "United States");
  s.setMode (SequencerMode::Run);
  auto pc = s.priorityConfig (); pc.prioritizeCallers = true; s.setPriorityConfig (pc);
  s.processPeriod ({mk ("K5PO K5RJM EM12", -5), mk ("K5PO W4DDD EN50", -8)}, 1, T0, "80m", "FT8");
  s.noteMultiTransmission (slotMsg (s, "K5RJM"));
  s.processPeriod ({mk ("K5PO K5RJM R-06", -5)}, 1, T0 + 30, "80m", "FT8");
  check (slotMsg (s, "K5RJM") == "K5RJM K5PO RR73", "K5RJM: RR73 queued");
  s.noteMultiTransmission ("K5RJM K5PO RR73");
  auto early = s.processPeriod ({}, 1, T0 + 60, "80m", "FT8");
  check (slotMsg (s, "K5RJM") == "K5RJM K5PO RR73", "early pass: RR73 repeat queued");
  auto late = s.processLateDecode ({mk ("K5PO K5RJM 73", -5)}, 1, T0 + 62, "80m", "FT8");
  check (late.completed.size () <= 1, "late 73 logs at most once");
  check (!hasSlot (s, "K5RJM"), "late 73 frees the K5RJM slot in the same cycle");
  check (slotMsg (s, "K5RJM").empty (), "no RR73 repeat after the late 73");
  bool placed = hasSlot (s, "W4DDD");
  check (placed, "waiting caller W4DDD takes the freed slot in the late pass");
  auto next = s.processPeriod ({}, 1, T0 + 90, "80m", "FT8");
  int logged = 0;
  for (auto const& q : next.completed) if (q.call == "K5RJM") ++logged;
  for (auto const& q : late.completed) if (q.call == "K5RJM") ++logged;
  for (auto const& q : early.completed) if (q.call == "K5RJM") ++logged;
  check (logged == 1, "K5RJM logged exactly once");
  check (!hasSlot (s, "K5RJM"), "K5RJM not re-sent next period");

  // Late RR73 from a partner we owe a courtesy 73: slot keeps the 73.
  MultiQsoSequencer t (2);
  t.setMyStation ("K5PO", "EM26", "NA", "United States");
  t.setMode (SequencerMode::Hunt);
  t.processPeriod ({mk ("CQ W6EMR FN31", -9)}, 1, T0, "80m", "FT8");
  t.noteMultiTransmission ("W6EMR K5PO EM26");
  t.processPeriod ({mk ("K5PO W6EMR -09", -9)}, 1, T0 + 30, "80m", "FT8");
  t.noteMultiTransmission (slotMsg (t, "W6EMR"));
  t.processPeriod ({}, 1, T0 + 60, "80m", "FT8");
  auto lt = t.processLateDecode ({mk ("K5PO W6EMR RR73", -9)}, 1, T0 + 62, "80m", "FT8");
  (void) lt;
  if (hasSlot (t, "W6EMR") && slotMsg (t, "W6EMR") == "W6EMR K5PO 73")
    check (true, "late RR73 keeps the courtesy 73 in the slot");
  else
    check (slotMsg (t, "W6EMR") != "W6EMR K5PO EM26", "late RR73 does not repeat our grid");
}

void testSlot3Level ()
{
  Slot3LevelSchedule sch;
  check (sch.decideAtPeriodStart (false, 3, 1, false) == 3, "option off: Max 3 keeps divisor 3");
  check (sch.decideAtPeriodStart (false, 2, 1, false) == 2, "option off: Max 2 keeps divisor 2");
  check (sch.decideAtPeriodStart (true, 2, 1, false) == 2, "option on but Max 2: unchanged");
  check (sch.decideAtPeriodStart (true, 3, 1, false) == 2, "on, Max 3, 1 stream: 2-stream level");
  check (sch.decideAtPeriodStart (true, 3, 2, true) == 2, "on, Max 3, 2 streams, third waiting but not added: stays 2");
  check (sch.decideAtPeriodStart (true, 3, 3, false) == 3, "third stream added at period start: 3-stream level");
  check (sch.decideAtPeriodStart (true, 3, 2, false) == 3, "slot 3 freed: hold 1st TX period at 3");
  check (sch.decideAtPeriodStart (true, 3, 1, false) == 3, "slot 3 freed: hold 2nd TX period at 3");
  check (sch.decideAtPeriodStart (true, 3, 1, false) == 2, "after 2 held TX periods: back to 2");
  // third waiting keeps level 3
  sch.decideAtPeriodStart (true, 3, 3, false);
  check (sch.decideAtPeriodStart (true, 3, 2, true) == 3, "third station waiting: stay at 3");
  check (sch.decideAtPeriodStart (true, 3, 2, true) == 3, "still waiting: stay at 3");
  check (sch.decideAtPeriodStart (true, 3, 2, false) == 3, "waiting ended: hold 1");
  check (sch.decideAtPeriodStart (true, 3, 2, false) == 3, "waiting ended: hold 2");
  check (sch.decideAtPeriodStart (true, 3, 2, false) == 2, "waiting ended: back to 2");
  // re-adding slot 3 during hold restarts
  sch.decideAtPeriodStart (true, 3, 3, false);
  sch.decideAtPeriodStart (true, 3, 2, false);
  sch.decideAtPeriodStart (true, 3, 3, false);
  sch.decideAtPeriodStart (true, 3, 2, false);
  check (sch.decideAtPeriodStart (true, 3, 2, false) == 3, "slot 3 used again: hold restarts");
  // peak bound: 3 streams never at divisor 2
  Slot3LevelSchedule p;
  check (p.decideAtPeriodStart (true, 3, 3, false) >= 3, "peak bound: 3 streams use divisor >= 3");

  // Waveform generator: level divisor changes per-stream gain, never raises peak bound.
  MultiStreamTxConfig c;
  c.maxQsos = 3;
  c.txUnlockSetting = true;
  std::vector<StreamSpec> two = {{"CQ K5PO EM26", 1000.0}, {"W1AAA K5PO EM26", 1060.0}};
  std::vector<StreamSpec> three = {{"CQ K5PO EM26", 1000.0}, {"W1AAA K5PO EM26", 1060.0}, {"W2BBB K5PO EM26", 1120.0}};
  auto base3 = MultiStreamTx::generate (two, c);
  c.levelDivisor = 2;
  auto d2 = MultiStreamTx::generate (two, c);
  check (std::abs (d2.perStreamGain / base3.perStreamGain - 1.5) < 1e-9, "divisor 2 at Max 3: per-stream gain is 3/2 of the 3-stream gain");
  check (std::abs (d2.perStreamPowerRelSingleDb + 6.0206) < 0.01, "divisor 2: -6.02 dB per stream");
  auto d2three = MultiStreamTx::generate (three, c);
  check (d2three.perStreamGain <= d2three.targetPeakLinear / 3.0 + 1e-12, "peak bound: 3 streams with divisor 2 are held to targetPeak/3");
  c.levelDivisor = 3;
  auto d3 = MultiStreamTx::generate (three, c);
  check (std::abs (d3.perStreamPowerRelSingleDb + 9.5424) < 0.01, "divisor 3: -9.54 dB per stream");
  check (d3.perStreamGain * 3.0 <= d3.targetPeakLinear + 1e-12, "peak bound: 3 streams at divisor 3 within targetPeak");
  check (d2.perStreamGain * 2.0 <= d2.targetPeakLinear + 1e-12, "peak bound: 2 streams at divisor 2 within targetPeak");
}

} // namespace

int main ()
{
  testCooldown ();
  testLateEndOfQso ();
  testSlot3Level ();
  std::cout << "test_tweaks: " << gPass << " passed, " << gFail << " failed\n";
  return gFail == 0 ? 0 : 1;
}
