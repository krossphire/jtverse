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

} // namespace

int main ()
{
  testItem1_DialMoveDebouncer ();
  testItem2_HeaderSlotCountSync ();
  std::cout << "test_alpha14: " << gPass << " passed, " << gFail << " failed\n";
  return gFail == 0 ? 0 : 1;
}
