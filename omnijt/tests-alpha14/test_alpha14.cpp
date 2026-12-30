// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Portable unit tests for alpha14 items 1-6.

#include "omnijt/Alpha11Ui.hpp"
#include "omnijt/MultiQsoSequencer.hpp"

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

} // namespace

int main ()
{
  testItem1_DialMoveDebouncer ();
  testItem2_HeaderSlotCountSync ();
  testItem3_WrapUpMode ();
  std::cout << "test_alpha14: " << gPass << " passed, " << gFail << " failed\n";
  return gFail == 0 ? 0 : 1;
}
