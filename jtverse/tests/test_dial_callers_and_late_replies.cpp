// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Portable unit tests for alpha14 items 1-6.

#include "jtverse/src/DisplayRules.hpp"
#include "jtverse/src/TxWaveformHandoff.hpp"
#include "jtverse/src/MultiQsoSequencer.hpp"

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
  else
    {
      ++gFail;
      std::cerr << "FAIL: " << msg << "\n";
    }
}

void testItem1_DialMoveDebouncer ()
{
  DialMoveDebouncer deb (100, 800);
  check (deb.update (14074000, 1000) == 0, "initial dial sets baseline without warning");
  check (deb.update (14074050, 1400) == 0, "50 Hz move below 100 Hz threshold does not warn");
  check (deb.update (14074050, 3000) == 0, "50 Hz settled still does not warn");

  // CAT jitter: jumps +150 Hz then returns within 400 ms -> no warning
  check (deb.update (14074150, 4000) == 0, "first +150 Hz sample starts debounce");
  check (deb.update (14074020, 4400) == 0, "jitter back within 100 Hz cancels pending warning");
  check (deb.update (14074020, 6000) == 0, "no warning after jitter cancelled");

  // Continuous tuning: 14074200 -> 14074500 -> 14075000, then settles for 800 ms
  check (deb.update (14074200, 7000) == 0, "tuning step 1 does not fire yet");
  check (deb.update (14074500, 7400) == 0, "tuning step 2 resets settle timer");
  check (deb.update (14075000, 7800) == 0, "tuning step 3 resets settle timer");
  check (deb.update (14075000, 8200) == 0, "400 ms after step 3 still settling");
  check (deb.update (14075000, 8600) == 1000, "800 ms settled fires once with 1000 Hz delta");
  check (deb.update (14075000, 9400) == 0, "does not re-fire on same settled dial");
  check (deb.settledDialHz () == 14075000, "settled dial updated to 14075000");

  // Reset on band change
  deb.reset (7074000);
  check (deb.update (7074000, 10000) == 0, "after reset to 40m dial, no warning");
  check (deb.update (7073500, 10400) == 0, "downward 500 Hz move starts debounce");
  check (deb.update (7073500, 11200) == 500, "downward 500 Hz move reports absolute delta 500");
}


void testItem2_HeaderSlotCountSync ()
{
  MultiQsoSequencer seq;
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMaxQsos (2);
  check (seq.maxQsos () == 2 && seq.effectiveMaxQsos () == 2 && seq.qsoSlots ().size () == 2,
         "setMaxQsos(2) sets effectiveMaxQsos and slots size to 2 immediately");
  seq.setMaxQsos (3);
  check (seq.maxQsos () == 3 && seq.effectiveMaxQsos () == 3 && seq.qsoSlots ().size () == 3,
         "setMaxQsos(3) sets effectiveMaxQsos and slots size to 3 immediately");
}


DecodedInput makeDecode (std::string const& msg, int snr = -10, int freq = 1000)
{
  DecodedInput d;
  parseFt8Message (msg, d);
  d.snr = snr;
  d.freqHz = freq;
  return d;
}

void testItem3_WrapUpMode ()
{
  MultiQsoSequencer seq;
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMaxQsos (3);
  seq.setMode (SequencerMode::Hunt);

  std::vector<DecodedInput> p1 = {
    makeDecode ("CQ W1AW FN31", -5, 1000),
    makeDecode ("CQ G3XYZ IO91", -12, 1200),
  };
  auto r1 = seq.processPeriod (p1, 1, 1000, "20m", "FT8");
  check (r1.qsoSlots[0].call == "W1AW" && r1.qsoSlots[1].call == "G3XYZ", "wrap-up setup: 2 CQs picked");

  seq.noteMultiTransmission ("W1AW K5PO EM26", 1000);
  seq.noteMultiTransmission ("G3XYZ K5PO EM26", 1060);

  std::vector<DecodedInput> p2 = {
    makeDecode ("K5PO W1AW -08", -6, 1000),
  };
  auto r2 = seq.processPeriod (p2, 1, 1030, "20m", "FT8");
  check (r2.qsoSlots[0].step == QsoStep::RReport && r2.qsoSlots[0].partnerReplied, "W1AW replied -> partnerReplied true");
  check (r2.qsoSlots[1].step == QsoStep::Grid && !r2.qsoSlots[1].partnerReplied, "G3XYZ cold -> partnerReplied false");

  seq.manualAdd (makeDecode ("CQ JA1AAA PM95", -14, 1500), 1, 1031, "20m", "FT8");
  bool doneNow = seq.activateWrapUp (false);
  check (!doneNow && seq.wrapUpActive (), "Wrap Up stays active while W1AW is live");
  check (seq.qsoSlots ()[1].isEmpty (), "Cold slot G3XYZ abandoned immediately on Wrap Up");
  check (!seq.hasNext () && seq.waitingCalls ().empty (), "Next and waiting callers cleared on Wrap Up");
  check (seq.qsoSlots ()[0].call == "W1AW", "Replied slot W1AW kept during Wrap Up");

  seq.noteMultiTransmission ("W1AW K5PO R-05", 1000);
  std::vector<DecodedInput> p3 = {
    makeDecode ("K5PO W1AW RR73", -6, 1000),
    makeDecode ("CQ DL1BBB JO50", -4, 1400),
    makeDecode ("K5PO F5CCC JN18", -7, 1600),
  };
  auto r3 = seq.processPeriod (p3, 1, 1060, "20m", "FT8");
  check (r3.completed.size () == 1 && r3.completed[0].call == "W1AW", "W1AW completes and logs during Wrap Up");
  check (r3.wrapUpDone && !seq.wrapUpActive (), "Wrap Up finishes and exits once last live slot completes");
  check (r3.qsoSlots[1].isEmpty () && r3.qsoSlots[2].isEmpty (), "No new CQs or callers picked during Wrap Up");
  check (r3.cqMessage.empty (), "No CQ emitted during Wrap Up");

  seq.processPeriod ({ makeDecode ("CQ N0COLD EN34", -10, 1100) }, 1, 1100, "20m", "FT8");
  check (seq.activateWrapUp (false), "Wrap Up with only cold slot finishes immediately");
  check (!seq.wrapUpActive () && !seq.hasActiveSlots (), "Cold slot dropped and Wrap Up exited");

  seq.setMode (SequencerMode::Run);
  seq.processPeriod ({ makeDecode ("K5PO K1LIVE FN42", -5, 1100) }, 1, 1130, "20m", "FT8");
  check (!seq.activateWrapUp (false) && seq.wrapUpActive (), "Wrap Up active for replied Run caller");
  seq.clearActiveForQsy (1140, "20m", "FT8");
  check (!seq.wrapUpActive (), "QSY clears Wrap Up state");
}


void testItem4_PrioritizeCallers ()
{
  // Scenario A: 20m Dec 30 log reproduction — DL8GG calls while slot 1 is free and M0UTD CQs.
  {
    MultiQsoSequencer seq;
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMaxQsos (2);
    seq.setMode (SequencerMode::Hunt);
    auto cfg = PriorityConfig::defaults ();
    cfg.prioritizeCallers = true;
    seq.setPriorityConfig (cfg);

    // 14:35:15: VA3FDS picked into slot 0
    seq.processPeriod ({ makeDecode ("CQ VA3FDS FN04", -6, 1527) }, 1, 143515, "20m", "FT8");
    seq.noteMultiTransmission ("VA3FDS K5PO EM26", 1030);

    // 14:35:45: DL8GG calls K5PO while M0UTD sends CQ DX; slot 1 is free
    auto r = seq.processPeriod ({
      makeDecode ("CQ DX M0UTD IO83", -4, 458),
      makeDecode ("K5PO DL8GG -18", -12, 777),
    }, 1, 143545, "20m", "FT8");
    check (r.qsoSlots[1].call == "DL8GG", "DL8GG takes free slot 1 ahead of M0UTD CQ");
    check (r.qsoSlots[1].nextTxMessage == "DL8GG K5PO R-12", "DL8GG gets R-report immediately");
  }

  // Scenario B: Both slots full (VA3FDS try 1 + M0UTD try 1, neither replied), DL8GG calls -> bumps unanswered slot!
  {
    MultiQsoSequencer seq;
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMaxQsos (2);
    seq.setMode (SequencerMode::Hunt);

    seq.processPeriod ({
      makeDecode ("CQ VA3FDS FN04", -6, 1527),
      makeDecode ("CQ DX M0UTD IO83", -4, 458),
    }, 1, 143545, "20m", "FT8");
    seq.noteMultiTransmission ("VA3FDS K5PO EM26", 1030);
    seq.noteMultiTransmission ("M0UTD K5PO EM26", 1090);

    // Next period: VA3FDS replies, M0UTD still silent, DL8GG calls us
    auto r = seq.processPeriod ({
      makeDecode ("K5PO VA3FDS -02", -11, 1527),
      makeDecode ("K5PO DL8GG -18", -13, 776),
    }, 1, 143615, "20m", "FT8");
    bool hasVa3 = (r.qsoSlots[0].call == "VA3FDS" && r.qsoSlots[0].step == QsoStep::RReport)
               || (r.qsoSlots[1].call == "VA3FDS" && r.qsoSlots[1].step == QsoStep::RReport);
    bool hasDl8 = (r.qsoSlots[0].call == "DL8GG" && r.qsoSlots[0].step == QsoStep::RReport)
               || (r.qsoSlots[1].call == "DL8GG" && r.qsoSlots[1].step == QsoStep::RReport);
    check (hasVa3, "replied slot VA3FDS is never bumped");
    check (hasDl8, "DL8GG replaces unanswered M0UTD immediately");
    check (r.callerBumpNotices.size () == 1, "callerBumpNotices emits one flash notice");
    check (!seq.isSessionDupe ("M0UTD", "20m", "FT8", 143620), "bumped M0UTD is NOT marked worked and stays eligible");
  }

  // Scenario C: Needed new DXCC still beats caller; dupe caller is ignored; OFF matches alpha13
  {
    MultiQsoSequencer seq;
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMaxQsos (1);
    seq.setMaxQsos (2);
    seq.setMode (SequencerMode::Hunt);

    auto dx = makeDecode ("CQ P5DX PM29", -15, 900);
    dx.neededDxcc = true;
    auto caller = makeDecode ("K5PO DL8GG -12", -10, 777);
    auto r = seq.processPeriod ({ dx, caller }, 1, 150000, "20m", "FT8");
    check (r.qsoSlots[0].call == "P5DX", "needed DXCC still takes slot 0 ahead of caller");
    check (r.qsoSlots[1].call == "DL8GG", "caller takes slot 1 after needed DXCC");

    // Needed DXCC slot is never bumped by a caller even when unanswered
    seq.noteMultiTransmission ("P5DX K5PO EM26", 1000);
    seq.noteMultiTransmission ("DL8GG K5PO R-10", 1060);
    auto r2 = seq.processPeriod ({ makeDecode ("K5PO F5CALL -05", -5, 1100) }, 1, 150030, "20m", "FT8");
    check (r2.qsoSlots[0].call == "P5DX", "needed DXCC slot is never bumped by a caller");

    // Checkbox OFF: alpha13 behavior (Hunt picks CQ, caller waits)
    MultiQsoSequencer seqOff;
    seqOff.setMyStation ("K5PO", "EM26", "NA", "United States");
    seqOff.setMaxQsos (2);
    seqOff.setMode (SequencerMode::Hunt);
    auto cfgOff = PriorityConfig::defaults ();
    cfgOff.prioritizeCallers = false;
    seqOff.setPriorityConfig (cfgOff);
    auto rOff = seqOff.processPeriod ({
      makeDecode ("CQ VA3FDS FN04", -6, 1527),
      makeDecode ("CQ DX M0UTD IO83", -4, 458),
      makeDecode ("K5PO DL8GG -18", -12, 777),
    }, 1, 160000, "20m", "FT8");
    check (rOff.qsoSlots[0].call != "DL8GG" && rOff.qsoSlots[1].call != "DL8GG",
           "with prioritizeCallers OFF, Hunt picks CQs like alpha13");
  }
}


void testItem5_LateReplySwap ()
{
  // Timing window checks
  check (canSwapLateMultiTx (false, 5.0, 15.0, false), "before audio starts: always allowed");
  check (canSwapLateMultiTx (true, 0.4, 15.0, false), "FT8 0.4 s into TX: allowed");
  check (canSwapLateMultiTx (true, 2.5, 15.0, false), "FT8 2.5 s into TX: allowed");
  check (!canSwapLateMultiTx (true, 3.0, 15.0, false), "FT8 3.0 s into TX: too late");
  check (canSwapLateMultiTx (true, 14.2, 15.0, false), "FT8 0.8 s before period start (pre-keyed): allowed");
  check (canSwapLateMultiTx (true, 0.8, 7.5, true), "FT4 0.8 s into TX: allowed");
  check (!canSwapLateMultiTx (true, 1.5, 7.5, true), "FT4 1.5 s into TX: too late");

  // VA3FDS 14:36:15 late-pass scenario: first pass had no VA3FDS reply, late pass brings K5PO VA3FDS -02
  MultiQsoSequencer seq;
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMaxQsos (2);
  seq.setMode (SequencerMode::Hunt);
  seq.processPeriod ({ makeDecode ("CQ VA3FDS FN04", -6, 1527) }, 1, 143515, "20m", "FT8");
  seq.noteMultiTransmission ("VA3FDS K5PO EM26", 1030);
  auto rEarly = seq.processPeriod ({}, 1, 143628, "20m", "FT8");
  check (rEarly.qsoSlots[0].nextTxMessage == "VA3FDS K5PO EM26", "early pass still queues Grid retry");

  auto rLate = seq.processLateDecode ({ makeDecode ("K5PO VA3FDS -02", -11, 1527) }, 1, 143630, "20m", "FT8");
  check (rLate.qsoSlots[0].step == QsoStep::RReport && rLate.qsoSlots[0].nextTxMessage == "VA3FDS K5PO R-06",
         "late pass advances VA3FDS to R-06 immediately");

  // Verify lock-free MultiTxHandoff swaps waveform without rig hold (rigChanges=false)
  MultiTxHandoff handoff;
  MultiTxPlayer player (handoff);
  handoff.beginPeriod ();
  player.start (48000, true);
  std::vector<float> newWave (2400, 0.25f);
  bool waitRig = handoff.publish (std::move (newWave), false);
  check (!waitRig, "late message swap requires no rig hold");
  // Play 1000 samples (> 10 ms fade-out + 10 ms fade-in at 48 kHz = 960 samples)
  float last = 0.0f;
  for (unsigned i = 0; i < 1200; ++i) last = player.sample (i, 0.5f);
  check (std::fabs (last - 0.25f) < 0.01f, "MultiTxPlayer smoothly fades into late-swapped waveform");
  player.stop ();
  handoff.endPeriod ();
}


void testItem6_MaxQsos1DrainEnds ()
{
  MultiQsoSequencer seq;
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMaxQsos (2);
  seq.setMode (SequencerMode::Run);

  // Start 1 QSO in slot 0 (KM4VNP) while Max QSOs is 2
  seq.processPeriod ({ makeDecode ("K5PO KM4VNP -10", -8, 1000) }, 1, 151400, "20m", "FT8");
  seq.noteMultiTransmission ("KM4VNP K5PO R-08", 1000);
  check (seq.effectiveMaxQsos () == 2 && seq.qsoSlots ()[0].call == "KM4VNP", "setup: KM4VNP active in slot 0 at Max 2");

  // Operator lowers Max QSOs to 1 mid-QSO: drain stays active while KM4VNP finishes
  seq.setMaxQsos (1);
  check (seq.maxQsos () == 1 && seq.effectiveMaxQsos () == 2 && seq.multiQsoPathActive (),
         "lowering to 1 mid-QSO keeps multi path open while pre-switch QSO finishes");

  // KM4VNP sends RR73 (completes) AND in the very same period Auto CQ gets a new caller KR4OKE
  auto r = seq.processPeriod ({
    makeDecode ("K5PO KM4VNP RR73", -8, 1000),
    makeDecode ("K5PO KR4OKE -05", -6, 1200),
  }, 1, 151430, "20m", "FT8");
  check (r.completed.size () == 1 && r.completed[0].call == "KM4VNP", "pre-switch KM4VNP completed");
  // Even if KR4OKE was picked into slot 0, KR4OKE is post-switch -> drain MUST end and prune slot 1!
  check (seq.effectiveMaxQsos () == 1 && seq.qsoSlots ().size () == 1 && !seq.multiQsoPathActive (),
         "drain ends once pre-switch QSO finishes even when Auto CQ refills slot 0");
}

} // namespace

int main ()
{
  testItem1_DialMoveDebouncer ();
  testItem2_HeaderSlotCountSync ();
  testItem3_WrapUpMode ();
  testItem4_PrioritizeCallers ();
  testItem5_LateReplySwap ();
  testItem6_MaxQsos1DrainEnds ();
  std::cout << "test_alpha14: " << gPass << " passed, " << gFail << " failed\n";
  return gFail == 0 ? 0 : 1;
}
