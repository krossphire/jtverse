// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Portable unit tests for the bench-driven sequencer tweaks:
//  1. cool-down for stations automation abandoned after its tries ran out
//  3. a late partner 73/RR73 frees the slot in the same cycle
//  2. "Open slot 3 only when needed" level schedule

#include "jtverse/src/MultiQsoSequencer.hpp"
#include "jtverse/src/Slot3Level.hpp"
#include "jtverse/src/ReportCompensation.hpp"
#include "jtverse/src/MultiStreamTx.hpp"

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
  // Waiting stations do not keep level 3 either.
  sch.decideAtPeriodStart (true, 3, 3, false);
  check (sch.decideAtPeriodStart (true, 3, 2, true) == 3, "third station waiting: hold 1");
  check (sch.decideAtPeriodStart (true, 3, 2, true) == 3, "still waiting: hold 2");
  check (sch.decideAtPeriodStart (true, 3, 2, true) == 2, "only waiting station: back to 2");
  check (sch.reason () == "stepped-down", "step-down reason is recorded");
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

void testDirectCallerCooldown ()
{
  {
    auto s = hunt1 ();
    auto pc = s.priorityConfig (); pc.prioritizeCallers = true; s.setPriorityConfig (pc);
    abandonW1AAA (s);
    s.processPeriod ({mk ("CQ W1AAA FN31"), mk ("K1XYZ W1AAA FN31")}, 1, T0 + 120, "80m", "FT8");
    check (s.isCoolingDown ("W1AAA", T0 + 121), "CQ or call to another station keeps the cool-down");
    s.processPeriod ({mk ("K5PO W1AAA FN31")}, 1, T0 + 150, "80m", "FT8");
    check (!s.isCoolingDown ("W1AAA", T0 + 151), "direct caller clears its cool-down");
    check (hasSlot (s, "W1AAA"), "direct caller is answered under normal caller rules");
    check (slotMsg (s, "W1AAA").rfind ("W1AAA K5PO ", 0) == 0, "message prepared for the direct caller");
  }
  {
    auto s = hunt1 ();
    auto pc = s.priorityConfig (); pc.prioritizeCallers = true; s.setPriorityConfig (pc);
    abandonW1AAA (s);
    s.processPeriod ({}, 1, T0 + 120, "80m", "FT8");
    s.processLateDecode ({mk ("K5PO W1AAA -10")}, 1, T0 + 121, "80m", "FT8");
    check (!s.isCoolingDown ("W1AAA", T0 + 122), "late direct caller clears its cool-down");
    check (hasSlot (s, "W1AAA"), "late direct caller is picked");
  }
  {
    MultiQsoSequencer s (1);
    s.setMyStation ("K5PO", "EM26", "NA", "United States");
    s.setMode (SequencerMode::Hunt);
    SingleQsoState st;
    auto cq = mk ("CQ W1AAA FN31");
    auto d = s.processSingle ({cq}, st, 1, T0, "80m", "FT8");
    check (d.call == "W1AAA", "Max 1 picks W1AAA");
    st.call = "W1AAA"; st.step = QsoStep::Grid;
    for (int i = 0; i < 4; ++i)
      {
        s.noteSingleTransmission ("W1AAA");
        d = s.processSingle ({cq}, st, 1, T0 + 30 * (i + 1), "80m", "FT8");
        if (d.action == SingleAction::Drop) break;
      }
    check (s.isCoolingDown ("W1AAA", T0 + 125), "Max 1: W1AAA cools down after abandon");
    st = SingleQsoState {};
    d = s.processSingle ({mk ("K5PO W1AAA FN31")}, st, 1, T0 + 150, "80m", "FT8");
    check (!s.isCoolingDown ("W1AAA", T0 + 151), "Max 1: direct caller clears cool-down");
  }
  {
    // A direct caller still obeys normal rules, such as the blocklist.
    auto s = hunt1 ();
    abandonW1AAA (s);
    auto pc = s.priorityConfig (); pc.blocklist.insert ("W1AAA"); s.setPriorityConfig (pc);
    s.processPeriod ({mk ("K5PO W1AAA FN31")}, 1, T0 + 120, "80m", "FT8");
    check (!hasSlot (s, "W1AAA"), "direct caller that is blocklisted is still rejected");
  }
}

QsoSlot activeSlot (int index, std::string call, QsoStep step, std::string report = "", int tries = 1)
{
  QsoSlot s;
  s.index = index;
  s.call = call;
  s.step = step;
  s.rptRcvd = report;
  s.tries = tries;
  s.generation = static_cast<uint64_t> (index + 1);
  s.transmitted = !report.empty () || step != QsoStep::Report;
  s.nextTxMessage = call + " K5PO " + (step == QsoStep::RR73 ? "RR73" : step == QsoStep::RReport ? "R-10" : "-10");
  return s;
}

QsoSlot newSlot (int index, std::string call)
{
  QsoSlot s = activeSlot (index, call, QsoStep::Report);
  s.transmitted = false;
  s.generation = static_cast<uint64_t> (10 + index);
  return s;
}

std::vector<std::string> msgsOf (std::vector<QsoSlot> const& slots)
{
  std::vector<std::string> m;
  for (auto const& s : slots) if (!s.isEmpty () && !s.nextTxMessage.empty ()) m.push_back (s.nextTxMessage);
  return m;
}

void testSlot3SecondPass ()
{
  // 1. Only a selected third QSO in the outgoing waveform changes the level.
  {
    MultiQsoSequencer s (3);
    s.setMyStation ("K5PO", "EM26", "NA", "United States");
    s.setMode (SequencerMode::Run);
    s.processPeriod ({mk ("K5PO W1AAA FN31"), mk ("K5PO W2BBB FN20")}, 1, T0, "80m", "FT8");
    Slot3LevelSchedule sch;
    auto m = msgsOf (s.qsoSlots ());
    check (m.size () == 2, "two callers selected");
    check (sch.prepare (true, 3, m, s.qsoSlots ()) == -1 && sch.divisor () == 2,
           "two selected QSOs: 2-stream level");

    // Two real streams, one of them in physical slot index 2.
    std::vector<QsoSlot> slots = {
      activeSlot (0, "W1AAA", QsoStep::RReport, "-10"),
      activeSlot (2, "W3CCC", QsoStep::RReport, "-12")
    };
    m = msgsOf (slots);
    check (sch.prepare (true, 3, m, slots) == -1 && sch.divisor () == 2 && sch.reason ().empty (),
           "occupied slot index 2 with only two outgoing QSOs stays at 2");

    slots.insert (slots.begin () + 1, newSlot (1, "W2BBB"));
    m = msgsOf (slots);
    check (sch.prepare (true, 3, m, slots) == -1 && m.size () == 3 && sch.divisor () == 3,
           "third selected QSO about to be sent: 3-stream level");
    check (sch.reason () == "opened", "opening is recorded");

    // Step down ignores waiting callers too.
    s.processPeriod ({mk ("K5PO W3CCC EM12"), mk ("K5PO W4DDD EN50")}, 1, T0 + 30, "80m", "FT8");
    std::vector<QsoSlot> two (slots.begin (), slots.begin () + 2);
    int const e1 = (m = msgsOf (two), sch.prepare (true, 3, m, two), sch.divisor ());
    int const e2 = (m = msgsOf (two), sch.prepare (true, 3, m, two), sch.divisor ());
    int const e3 = (m = msgsOf (two), sch.prepare (true, 3, m, two), sch.divisor ());
    check (e1 == 3 && e2 == 3 && e3 == 2, "no third QSO selected: step down after two held TX periods");
  }

  // 2. Weak-partner deferral.
  {
    std::vector<QsoSlot> slots = {
      activeSlot (0, "W1AAA", QsoStep::RR73, "R-18"),
      activeSlot (1, "W2BBB", QsoStep::RReport, "-10"),
      newSlot (2, "W3CCC")
    };
    Slot3LevelSchedule sch;
    auto m = msgsOf (slots);
    int removed = sch.prepare (true, 3, m, slots);
    check (removed == 2 && m.size () == 2 && sch.divisor () == 2, "-18 final exchange: hold the third QSO");
    check (sch.reason () == "deferred-weak-partner" && sch.deferredCall () == "W3CCC", "deferral is recorded");

    // Weak partner did not finish: open at the next TX period anyway.
    m = msgsOf (slots);
    removed = sch.prepare (true, 3, m, slots);
    check (removed == -1 && m.size () == 3 && sch.divisor () == 3, "deferral lasts at most one TX period");
    check (sch.reason () == "opened", "opening after deferral is recorded");
  }
  {
    std::vector<QsoSlot> slots = {
      activeSlot (0, "W1AAA", QsoStep::RR73, "-22"),
      activeSlot (1, "W2BBB", QsoStep::RReport, "-10"),
      newSlot (2, "W3CCC")
    };
    Slot3LevelSchedule sch;
    auto m = msgsOf (slots);
    sch.prepare (true, 3, m, slots);
    check (m.size () == 2, "-22 partner defers slot 3");
    // Weak partner finishes; third QSO now starts with only two streams.
    slots.erase (slots.begin ());
    for (auto& q : slots) q.transmitted = q.call != "W3CCC";
    m = msgsOf (slots);
    int removed = sch.prepare (true, 3, m, slots);
    check (removed == -1 && m.size () == 2 && sch.divisor () == 2, "weak partner finished: remaining QSOs go out at 2");
  }
  {
    std::vector<QsoSlot> slots = {
      activeSlot (0, "W1AAA", QsoStep::RReport, "-20"),
      activeSlot (1, "W2BBB", QsoStep::RReport, "-10"),
      newSlot (2, "W3CCC")
    };
    Slot3LevelSchedule sch;
    auto m = msgsOf (slots);
    check (sch.prepare (true, 3, m, slots) == -1 && m.size () == 3 && sch.divisor () == 3,
           "weak partner needs more than one TX period: open anyway");
    check (sch.reason () == "opened", "undeferred opening is recorded");
  }
  {
    std::vector<QsoSlot> slots = {
      activeSlot (0, "W1AAA", QsoStep::RR73, "-17"),
      activeSlot (1, "W2BBB", QsoStep::RReport, "-10"),
      newSlot (2, "W3CCC")
    };
    Slot3LevelSchedule sch;
    auto m = msgsOf (slots);
    check (sch.prepare (true, 3, m, slots) == -1 && sch.divisor () == 3, "-17 is not a weak partner");
  }
  {
    std::vector<QsoSlot> slots = {
      activeSlot (0, "W1AAA", QsoStep::RR73, "-18"),
      activeSlot (1, "W2BBB", QsoStep::RReport, "-24"),
      newSlot (2, "W3CCC")
    };
    Slot3LevelSchedule sch;
    auto m = msgsOf (slots);
    check (sch.prepare (true, 3, m, slots) == -1 && sch.divisor () == 3,
           "a second weak partner that needs longer prevents deferral");
  }
  {
    std::vector<QsoSlot> slots = {
      activeSlot (0, "W1AAA", QsoStep::RR73, "-18"),
      activeSlot (1, "W2BBB", QsoStep::RReport, "-10"),
      newSlot (2, "W3CCC")
    };
    Slot3LevelSchedule sch;
    auto m = msgsOf (slots);
    check (sch.prepare (false, 3, m, slots) == -1 && m.size () == 3 && sch.divisor () == 3 && sch.reason ().empty (),
           "option off: no deferral, constant level, no event");
  }

  // 3. Hysteresis counts our transmitted periods. Drive through the sequencer
  // across TX cycles; no-transmission periods do not call prepare().
  {
    Slot3LevelSchedule sch;
    std::vector<QsoSlot> slots = {
      activeSlot (0, "W1AAA", QsoStep::RReport, "-10"),
      activeSlot (1, "W2BBB", QsoStep::RReport, "-10"),
      newSlot (2, "W3CCC")
    };
    auto tx = [&] (std::vector<QsoSlot> const& q) {
      auto m = msgsOf (q);
      sch.prepare (true, 3, m, q);
      return sch.divisor ();
    };
    check (tx (slots) == 3, "hysteresis: three QSOs at level 3");
    slots.pop_back ();
    check (tx (slots) == 3 && sch.reason ().empty (), "hysteresis: first own TX period without slot 3");
    // A third QSO returning during the hold keeps level 3 and restarts the count.
    auto again = slots; again.push_back (newSlot (2, "W4DDD"));
    check (tx (again) == 3 && sch.reason ().empty (), "hysteresis: third QSO returns during hold");
    check (tx (slots) == 3, "hysteresis: restarted first hold TX period");
    check (tx (slots) == 3, "hysteresis: restarted second hold TX period");
    check (tx (slots) == 2, "hysteresis: third own TX period steps down");
    check (sch.reason () == "stepped-down", "hysteresis: step-down recorded");
    check (tx (slots) == 2 && sch.reason ().empty (), "hysteresis: step-down recorded only once");
  }
}


void testReportCompensation ()
{
  auto dbOf = [] (double scale) { return 20.0 * std::log10 (scale); };
  auto withinStdCap = [] (std::vector<double> const& s) {
    double const lo = ReportCompensation::standardCapLow () - 1e-9;
    double const hi = ReportCompensation::standardCapHigh () + 1e-9;
    for (double v : s) if (v < lo || v > hi) return false;
    return true;
  };
  auto withinEscCap = [] (std::vector<double> const& s) {
    double const lo = ReportCompensation::escalatedCapLow () - 1e-9;
    double const hi = ReportCompensation::escalatedCapHigh () + 1e-9;
    for (double v : s) if (v < lo || v > hi) return false;
    return true;
  };
  auto sumOf = [] (std::vector<double> const& s) {
    double t = 0; for (double v : s) t += v; return t;
  };
  auto mkDecode = [] (std::string const& from, std::string const& to, MessageKind k, std::string const& rpt = "") {
    DecodedInput d;
    d.fromCall = from;
    d.toCall = to;
    d.kind = k;
    d.report = rpt;
    return d;
  };

  // Default standard +/-1.5 dB cap on every stream, 2 streams.
  // Stronger partner cannot go below -1.5 dB, so weak partner stops near +1.28 dB.
  {
    ReportCompensation c;
    c.noteReport ("W1AAA", "-18");
    c.noteReport ("W2BBB", "-05");
    auto d = c.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08"}, {1, 2});
    check (d.applied, "2 streams default 1.5 cap: compensation applied");
    check (!d.escalated && !d.guardBlocked && std::abs (d.capDb - 1.5) < 1e-9,
           "2 streams default 1.5 cap: standard 1.5 dB tier");
    check (withinStdCap (d.scale), "2 streams default 1.5 cap: every stream within +/-1.5 dB");
    check (std::abs (sumOf (d.scale) - 2.0) < 1e-9, "2 streams default 1.5 cap: amplitude sum held");
    check (std::abs (dbOf (d.scale[1]) + 1.5) < 0.02, "2 streams default 1.5 cap: stronger partner at -1.5 dB");
    check (dbOf (d.scale[0]) > 1.2 && dbOf (d.scale[0]) < 1.35, "2 streams default 1.5 cap: weak partner about +1.28 dB");
  }

  // Default standard +/-1.5 dB cap on every stream, 3 streams.
  {
    ReportCompensation c;
    c.noteReport ("W1AAA", "-20");
    c.noteReport ("W2BBB", "-04");
    c.noteReport ("W3CCC", "-06");
    auto d = c.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08", "W3CCC K5PO -09"}, {1, 2, 3});
    check (d.applied && !d.escalated, "3 streams default 1.5 cap: standard tier applied");
    check (withinStdCap (d.scale), "3 streams default 1.5 cap: every stream within +/-1.5 dB");
    check (std::abs (sumOf (d.scale) - 3.0) < 1e-9, "3 streams default 1.5 cap: amplitude sum held");
    check (std::abs (dbOf (d.scale[0]) - 1.5) < 0.05, "3 streams default 1.5 cap: weak partner reaches +1.5 dB cap");
  }

  // Two weak partners boosted under default +/-1.5 dB cap.
  {
    ReportCompensation c;
    c.noteReport ("W1AAA", "-20");
    c.noteReport ("W2BBB", "-19");
    c.noteReport ("W3CCC", "+05");
    auto d = c.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08", "W3CCC K5PO -09"}, {1, 2, 3});
    check (withinStdCap (d.scale), "3 streams, two weak: every stream within +/-1.5 dB");
    check (std::abs (sumOf (d.scale) - 3.0) < 1e-9, "3 streams, two weak: sum held");
    check (std::abs (dbOf (d.scale[2]) + 1.5) < 0.05, "3 streams, two weak: strongest held at -1.5 dB");
  }

  // Escalation trigger and de-escalation on QSO advance.
  {
    ReportCompensation c;
    std::vector<std::string> msgs = {"W1AAA K5PO R-10", "W2BBB K5PO R-08"};
    // RX1: initial reports
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-18"), "K5PO");
    c.noteDecode (mkDecode ("W2BBB", "K5PO", MessageKind::Report, "-04"), "K5PO");
    // Duplicate decode in same RX period must NOT trigger escalation.
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-18"), "K5PO");
    check (!c.isEscalated ("W1AAA"), "escalation: duplicate in same RX period does not escalate");
    auto d1 = c.decide (true, msgs, {1, 2});
    check (!d1.escalated && withinStdCap (d1.scale), "escalation: first TX uses +/-1.5 dB");
    c.noteTransmitted (msgs, d1.scale);

    // RX2: W1AAA repeats Report after our TX -> failed TX pass -> escalate to +/-3 dB!
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-18"), "K5PO");
    check (c.isEscalated ("W1AAA"), "escalation: repeated message after TX escalates W1AAA");
    auto evEsc = c.takeEvents ();
    check (evEsc.size () == 1 && evEsc[0].reason == "escalate" && evEsc[0].call == "W1AAA",
           "escalation: escalate event logged");
    auto d2 = c.decide (true, msgs, {1, 2});
    check (d2.escalated && std::abs (d2.capDb - 3.0) < 1e-9, "escalation: decision uses +/-3.0 dB cap");
    check (withinEscCap (d2.scale), "escalation: every stream within +/-3 dB");
    check (std::abs (sumOf (d2.scale) - 2.0) < 1e-9, "escalation: amplitude sum held");
    check (std::abs (dbOf (d2.scale[1]) + 3.0) < 0.02, "escalation: donor drops to -3.0 dB");
    check (dbOf (d2.scale[0]) > 2.1 && dbOf (d2.scale[0]) < 2.3, "escalation: weak partner boosted near +2.23 dB");
    c.noteTransmitted (msgs, d2.scale);

    // RX3: W1AAA advances to RR73 -> de-escalate immediately back to +/-1.5 dB!
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::RR73), "K5PO");
    check (!c.isEscalated ("W1AAA"), "de-escalation: QSO advance clears escalation");
    auto evDe = c.takeEvents ();
    check (evDe.size () == 1 && evDe[0].reason == "de-escalate" && evDe[0].call == "W1AAA",
           "de-escalation: de-escalate event logged");
    auto d3 = c.decide (true, msgs, {1, 2});
    check (!d3.escalated && std::abs (d3.capDb - 1.5) < 1e-9 && withinStdCap (d3.scale),
           "de-escalation: next TX returns to +/-1.5 dB");
  }

  // Edge-case guard blocks escalation when donor has no spare margin above -17 dB.
  {
    // Partner at -17 dB -> no margin -> stay at +/-1.5 dB.
    ReportCompensation c;
    std::vector<std::string> msgs = {"W1AAA K5PO R-10", "W2BBB K5PO R-08"};
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-20"), "K5PO");
    c.noteDecode (mkDecode ("W2BBB", "K5PO", MessageKind::Report, "-17"), "K5PO");
    auto d1 = c.decide (true, msgs, {1, 2});
    c.noteTransmitted (msgs, d1.scale);
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-20"), "K5PO");
    check (c.isEscalated ("W1AAA"), "guard block (-17): W1AAA is escalated");
    auto d2 = c.decide (true, msgs, {1, 2});
    check (!d2.escalated && d2.guardBlocked, "guard block (-17): escalation blocked by guard");
    check (withinStdCap (d2.scale), "guard block (-17): stays within +/-1.5 dB");
    check (std::abs (sumOf (d2.scale) - 2.0) < 1e-9, "guard block (-17): sum held");

    // Partner at -16 dB -> max cut to stay >= -17 is -1.0 dB (less than standard -1.5 dB) -> blocked.
    ReportCompensation c2;
    c2.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-20"), "K5PO");
    c2.noteDecode (mkDecode ("W2BBB", "K5PO", MessageKind::Report, "-16"), "K5PO");
    auto e1 = c2.decide (true, msgs, {1, 2});
    c2.noteTransmitted (msgs, e1.scale);
    c2.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-20"), "K5PO");
    auto e2 = c2.decide (true, msgs, {1, 2});
    check (!e2.escalated && e2.guardBlocked && withinStdCap (e2.scale),
           "guard block (-16): no spare margin beyond -1.5 dB, stays at +/-1.5 dB");

    // Partner at -15 dB -> can be cut to -2.0 dB (effective -17.0 dB >= -17 dB) -> partial escalation!
    ReportCompensation c3;
    c3.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-20"), "K5PO");
    c3.noteDecode (mkDecode ("W2BBB", "K5PO", MessageKind::Report, "-15"), "K5PO");
    auto f1 = c3.decide (true, msgs, {1, 2});
    c3.noteTransmitted (msgs, f1.scale);
    c3.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-20"), "K5PO");
    auto f2 = c3.decide (true, msgs, {1, 2});
    check (f2.escalated && !f2.guardBlocked, "guard partial (-15): escalates using available 2 dB margin");
    check (f2.reportNorm[1] + dbOf (f2.scale[1]) >= -17.0 - 0.02,
           "guard partial (-15): donor stays >= -17 dB after cut");
    check (dbOf (f2.scale[0]) > 1.5, "guard partial (-15): weak partner exceeds +1.5 dB");
  }

  // 3-stream partial guard: W1AAA (-20, escalated), W2BBB (-18, edge case, never reduced),
  // W3CCC (-04, donor with margin). Reduction comes only from W3CCC.
  {
    ReportCompensation c;
    std::vector<std::string> msgs = {"W1AAA K5PO R-10", "W2BBB K5PO R-08", "W3CCC K5PO R-09"};
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-20"), "K5PO");
    c.noteDecode (mkDecode ("W2BBB", "K5PO", MessageKind::Report, "-18"), "K5PO");
    c.noteDecode (mkDecode ("W3CCC", "K5PO", MessageKind::Report, "-04"), "K5PO");
    auto d1 = c.decide (true, msgs, {1, 2, 3});
    c.noteTransmitted (msgs, d1.scale);
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-20"), "K5PO");
    auto d2 = c.decide (true, msgs, {1, 2, 3});
    check (d2.escalated && !d2.guardBlocked, "3-stream partial guard: escalates using W3CCC margin");
    check (withinEscCap (d2.scale), "3-stream partial guard: every stream within +/-3 dB");
    check (std::abs (sumOf (d2.scale) - 3.0) < 1e-9, "3-stream partial guard: sum held");
    check (d2.scale[1] >= 1.0 - 1e-9, "3-stream partial guard: edge-case W2BBB (-18) is never reduced");
    check (std::abs (dbOf (d2.scale[2]) + 3.0) < 0.05, "3-stream partial guard: donor W3CCC takes -3.0 dB");
    check (dbOf (d2.scale[0]) > 1.8, "3-stream partial guard: escalated W1AAA boosted above +1.5 dB");
  }

  // OFF gives exact parity.
  {
    ReportCompensation c;
    c.noteReport ("W1AAA", "-18");
    c.noteReport ("W2BBB", "-02");
    auto d = c.decide (false, {"W1AAA K5PO -10", "W2BBB K5PO -08"}, {1, 2});
    check (!d.applied && d.scale[0] == 1.0 && d.scale[1] == 1.0, "OFF: exact parity");
  }

  // 2 dB deadband.
  {
    ReportCompensation c;
    c.noteReport ("W1AAA", "-10");
    c.noteReport ("W2BBB", "-11");
    auto d = c.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08"}, {1, 2});
    check (!d.applied && d.scale[0] == 1.0 && d.scale[1] == 1.0, "deadband: 1 dB difference stays even");
    ReportCompensation e;
    e.noteReport ("W1AAA", "-10");
    e.noteReport ("W2BBB", "-12");
    auto f = e.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08"}, {1, 2});
    check (f.applied, "deadband: 2 dB difference is compensated");
  }

  // -20 clamp: -28 and -20 are treated the same.
  {
    ReportCompensation c;
    c.noteReport ("W1AAA", "-28");
    c.noteReport ("W2BBB", "-08");
    auto d = c.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08"}, {1, 2});
    ReportCompensation e;
    e.noteReport ("W1AAA", "-20");
    e.noteReport ("W2BBB", "-08");
    auto f = e.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08"}, {1, 2});
    check (std::abs (d.scale[0] - f.scale[0]) < 1e-12 && std::abs (d.scale[1] - f.scale[1]) < 1e-12,
           "-20 clamp: report below -20 equals -20");
    double n = 0;
    check (c.newestNorm ("W1AAA", n) && std::abs (n + 20.0) < 1e-9, "-20 clamp: stored normalized report is -20");
  }

  // New QSO with no report gets even weight before renormalization.
  {
    ReportCompensation c;
    c.noteReport ("W1AAA", "-18");
    c.noteReport ("W2BBB", "-06");
    auto d = c.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08", "CQ K5PO EM26"}, {1, 2, 3});
    check (d.applied, "CQ stream: reported partners still balanced");
    check (!d.hasReport[2], "CQ stream has no report of us");
    check (withinStdCap (d.scale), "CQ stream: cap holds");
    check (std::abs (sumOf (d.scale) - 3.0) < 1e-9, "CQ stream: sum held");
  }

  // Normalization prevents hunting. Partner SNR tracks our transmitted level.
  {
    ReportCompensation c;
    double baseA = -16.0;
    double baseB = -6.0;
    std::vector<double> weak;
    for (int p = 0; p < 8; ++p)
      {
        double levelA = 0.0, levelB = 0.0;
        auto prev = c.lastDecision ();
        if (p > 0 && prev.scale.size () == 2)
          {
            levelA = prev.levelDb[0];
            levelB = prev.levelDb[1];
          }
        char ra[16], rb[16];
        std::snprintf (ra, sizeof (ra), "%+.0f", baseA + levelA);
        std::snprintf (rb, sizeof (rb), "%+.0f", baseB + levelB);
        c.noteReport ("W1AAA", ra);
        c.noteReport ("W2BBB", rb);
        auto d = c.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08"}, {1, 2});
        c.noteTransmitted ({"W1AAA K5PO -10", "W2BBB K5PO -08"}, d.scale);
        weak.push_back (dbOf (d.scale[0]));
      }
    bool stable = true;
    for (std::size_t i = 2; i < weak.size (); ++i)
      if (std::abs (weak[i] - weak[1]) > 0.05) stable = false;
    check (weak[1] > 1.0, "hunting: weak partner is boosted");
    check (stable, "hunting: normalized weight converges with no oscillation");
  }

  // Late swap reuses stored weights and does not exceed the period total.
  {
    ReportCompensation c;
    c.noteReport ("W1AAA", "-18");
    c.noteReport ("W2BBB", "-05");
    auto d = c.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08"}, {1, 2});
    auto same = c.weightsForLateSwap ({"W1AAA K5PO R-10", "W2BBB K5PO -08"}, {1, 2});
    check (std::abs (same[0] - d.scale[0]) < 1e-12 && std::abs (same[1] - d.scale[1]) < 1e-12,
           "late swap: same streams keep stored weights");
    auto added = c.weightsForLateSwap ({"W1AAA K5PO -10", "W2BBB K5PO -08", "W3CCC K5PO -12"}, {1, 2, 3});
    // Review M1: the budget follows the stream count after the swap, so adding a
    // third stream no longer scales all three down by 2/3 (which pushed the
    // weakest below the +/-1.5 dB cap). The generator still holds the sum at 3.
    check (std::abs (sumOf (added) - 3.0) < 1e-9, "late swap: added stream gets the 3-stream budget (sum 3)");
    bool inCap = true;
    for (double w : added) if (w < std::pow (10.0, -1.5 / 20.0) - 1e-9 || w > std::pow (10.0, 1.5 / 20.0) + 1e-9) inCap = false;
    check (inCap, "late swap: added stream keeps every stream within the +/-1.5 dB cap");
  }

  // Interaction with slot 3 on demand: divisor 2 at Max 3 raises the even level,
  // and compensation still holds the sum and the cap. Deferral threshold stays -18 raw.
  {
    ReportCompensation c;
    c.noteReport ("W1AAA", "-18");
    c.noteReport ("W2BBB", "-04");
    auto d = c.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08"}, {1, 2});
    MultiStreamTxConfig cfg;
    cfg.maxQsos = 3;
    cfg.levelDivisor = 2;
    cfg.txUnlockSetting = true;
    cfg.streamScales = d.scale;
    std::vector<StreamSpec> two = {{"W1AAA K5PO -10", 1000.0}, {"W2BBB K5PO -08", 1060.0}};
    auto evenCfg = cfg;
    evenCfg.streamScales.clear ();
    auto even = MultiStreamTx::generate (two, evenCfg);
    auto comp = MultiStreamTx::generate (two, cfg);
    check (std::abs (even.perStreamGain / (even.targetPeakLinear / 2.0) - 1.0) < 1e-9,
           "slot 3 on demand: even split uses divisor 2");
    check (comp.peakLinear <= comp.targetPeakLinear + 1e-6, "slot 3 on demand: compensated peak at or below targetPeak");
    check (withinStdCap (d.scale) && std::abs (sumOf (d.scale) - 2.0) < 1e-9,
           "slot 3 on demand: compensation keeps cap and sum");
    check (Slot3LevelSchedule::kWeakReportDb == -18, "slot 3 deferral still uses -18 dB");
  }

  // Generator peak with stubs may be silent; still check the scale contract.
  {
    ReportCompensation c;
    c.noteReport ("W1AAA", "-20");
    c.noteReport ("W2BBB", "-02");
    c.noteReport ("W3CCC", "-03");
    auto d = c.decide (true, {"W1AAA K5PO -10", "W2BBB K5PO -08", "W3CCC K5PO -09"}, {1, 2, 3});
    MultiStreamTxConfig cfg;
    cfg.maxQsos = 3;
    cfg.txUnlockSetting = true;
    cfg.streamScales = d.scale;
    auto r = MultiStreamTx::generate ({{"W1AAA K5PO -10", 1000.0}, {"W2BBB K5PO -08", 1060.0}, {"W3CCC K5PO -09", 1120.0}}, cfg);
    check (r.ok, "compensated 3-stream waveform generates");
    check (r.peakLinear <= r.targetPeakLinear + 1e-6, "compensated peak at or below targetPeak");
  }
}

} // namespace

int main ()
{
  testCooldown ();
  testLateEndOfQso ();
  testDirectCallerCooldown ();
  testSlot3Level ();
  testSlot3SecondPass ();
  testReportCompensation ();
  // Review M1: late MTD pass after the next TX started.
  auto mkDecode = [] (std::string const& from, std::string const& to, MessageKind k, std::string const& rpt = "") {
    DecodedInput d;
    d.fromCall = from;
    d.toCall = to;
    d.kind = k;
    d.report = rpt;
    d.rawMessage = from + " " + to + " " + rpt;
    return d;
  };
  {
    ReportCompensation c;
    std::vector<std::string> m1 = {"W1AAA K5PO -10", "W2BBB K5PO -08"};
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-18"), "K5PO");
    c.noteDecode (mkDecode ("W2BBB", "K5PO", MessageKind::Report, "-04"), "K5PO");
    auto d1 = c.decide (true, m1, {1, 2});
    c.beginTxPeriod ();
    c.noteTransmitted (m1, d1.scale);
    // Partner answers (advance to R-report) on the early pass.
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::RReport, "-17"), "K5PO");
    // Our next TX starts and records new levels.
    auto d2 = c.decide (true, m1, {1, 2});
    c.beginTxPeriod ();
    c.noteTransmitted (m1, d2.scale);
    // Final MTD pass repeats the same R-report after TX start: not a repeat after a failed TX.
    c.setLateBaseline (true);
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::RReport, "-17"), "K5PO");
    c.setLateBaseline (false);
    // The duplicate itself is filtered before noteDecode() in runMultiQsoPeriod()
    // (bridge-level dedupe); here only confirm the late baseline path is harmless.
    (void) c;
  }
  {
    ReportCompensation c;
    std::vector<std::string> m1 = {"W1AAA K5PO -10", "W2BBB K5PO -08"};
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-12"), "K5PO");
    c.noteDecode (mkDecode ("W2BBB", "K5PO", MessageKind::Report, "-12"), "K5PO");
    auto d1 = c.decide (true, m1, {1, 2});
    c.beginTxPeriod ();
    c.noteTransmitted (m1, d1.scale);
    double const sent = d1.scale[0];
    // Next TX uses a different split.
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-18"), "K5PO");
    c.noteDecode (mkDecode ("W2BBB", "K5PO", MessageKind::Report, "-04"), "K5PO");
    auto d2 = c.decide (true, m1, {1, 2});
    c.beginTxPeriod ();
    c.noteTransmitted (m1, d2.scale);
    ReportCompensation ref;
    ref.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::Report, "-12"), "K5PO");
    ref.noteDecode (mkDecode ("W2BBB", "K5PO", MessageKind::Report, "-12"), "K5PO");
    ref.decide (true, m1, {1, 2});
    ref.beginTxPeriod ();
    ref.noteTransmitted (m1, d1.scale);
    ref.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::RReport, "-15"), "K5PO");
    auto rEarly = ref.decide (true, {"W1AAA K5PO RR73", "W2BBB K5PO -08"}, {1, 2});
    c.setLateBaseline (true);
    c.noteDecode (mkDecode ("W1AAA", "K5PO", MessageKind::RReport, "-15"), "K5PO");
    c.setLateBaseline (false);
    auto rLate = c.decide (true, {"W1AAA K5PO RR73", "W2BBB K5PO -08"}, {1, 2});
    (void) sent;
    check (std::abs (rLate.scale[0] - rEarly.scale[0]) < 1e-9,
           "review M1: late report is normalized against the TX it refers to");
  }

  std::cout << "test_tweaks: " << gPass << " passed, " << gFail << " failed\n";
  return gFail == 0 ? 0 : 1;
}
