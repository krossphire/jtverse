// JTverse 0.1.0-alpha8 offline tests: Max QSOs = 1 automation.
#include "jtverse/src/MultiQsoSequencer.hpp"
#include <iostream>
#include <string>
#include <vector>

using namespace omnijt;
namespace {
int passed = 0, failed = 0;
const int64_t now = 1798576200;
void check (bool c, std::string const& d)
{
  std::cout << (c ? "  [PASS] " : "  [FAIL] ") << d << "\n";
  c ? ++passed : ++failed;
}
DecodedInput mk (std::string const& msg, double dist = 1000)
{
  DecodedInput d;
  parseFt8Message (msg, d);
  d.snr = -10;
  d.distanceKm = dist;
  d.country = "X";
  d.continent = "NA";
  d.periodParity = 0;
  return d;
}
void init (MultiQsoSequencer& s, SequencerMode mode)
{
  s.setMyStation ("K5PO", "EM26", "NA", "United States");
  s.setMode (mode);
}
SingleDecision idle (MultiQsoSequencer& s, std::vector<DecodedInput> const& d, std::string const& mode = "FT8")
{
  return s.processSingle (d, SingleQsoState {}, 0, now, "20m", mode);
}
SingleQsoState active (std::string const& c, QsoStep step = QsoStep::Grid, bool manual = false)
{
  SingleQsoState st;
  st.call = c; st.step = step; st.manual = manual;
  return st;
}
}

int main ()
{
  {
    MultiQsoSequencer s (1); init (s, SequencerMode::Hunt);
    check (s.dupeWindowDays () == 30, "default dupe window is 30 days");
    auto dupe = mk ("CQ W1AAA FN31", 9000);
    dupe.logLastWorkedUtcSec = now - 10 * 86400;
    auto other = mk ("CQ W1AAB FN42", 500);
    auto d = idle (s, {dupe, other});
    check (d.action == SingleAction::Pick && d.call == "W1AAB" && d.decodeIndex == 1,
           "Auto Call skips a 10-day-old dupe with a 30-day window");

    MultiQsoSequencer r (1); init (r, SequencerMode::Run);
    auto caller = mk ("K5PO W1AAA FN31", 9000);
    caller.logLastWorkedUtcSec = now - 10 * 86400;
    d = idle (r, {caller, mk ("K5PO W1AAB FN42", 500)});
    check (d.action == SingleAction::Pick && d.call == "W1AAB",
           "Auto CQ skips a 10-day-old dupe with a 30-day window");

    MultiQsoSequencer old (1); init (old, SequencerMode::Hunt);
    dupe.logLastWorkedUtcSec = now - 31 * 86400;
    d = idle (old, {dupe});
    check (d.action == SingleAction::Pick && d.call == "W1AAA", "31-day-old station is eligible again");
  }
  {
    MultiQsoSequencer s (1); init (s, SequencerMode::Hunt);
    auto close = mk ("CQ W3ABC EM26", 100);
    close.newCall = true;
    auto dx = mk ("CQ JA1ABC PM95", 11000);
    dx.continent = "AS";
    dx.neededDxcc = true;
    auto d = idle (s, {close, dx});
    check (d.action == SingleAction::Pick && d.call == "JA1ABC", "needed DXCC is picked over a closer new call");

    MultiQsoSequencer r (1); init (r, SequencerMode::Run);
    auto c1 = mk ("K5PO W3ABC EM26", 100); c1.newCall = true;
    auto c2 = mk ("K5PO JA1ABC PM95", 11000); c2.neededDxcc = true; c2.continent = "AS";
    d = idle (r, {c1, c2});
    check (d.action == SingleAction::Pick && d.call == "JA1ABC", "Auto CQ picks needed DXCC over a closer new call");
  }
  {
    MultiQsoSequencer s (1); init (s, SequencerMode::Hunt);
    auto eu = mk ("CQ EU DL1ABC JO31", 8000);
    eu.continent = "EU";
    eu.neededDxcc = true;
    auto d = idle (s, {eu});
    check (d.action == SingleAction::None, "CQ EU is not answered from North America");
    d = idle (s, {eu, mk ("CQ W3ABC EM26", 100)});
    check (d.action == SingleAction::Pick && d.call == "W3ABC", "another station is picked instead of CQ EU");
  }
  for (SequencerMode mode : {SequencerMode::Run, SequencerMode::Hunt})
    {
      MultiQsoSequencer s (1); init (s, mode);
      std::string const label = mode == SequencerMode::Run ? "Auto CQ" : "Auto Call";
      auto first = mk (mode == SequencerMode::Run ? "K5PO W1AAA FN31" : "CQ W1AAA FN31", 5000);
      auto next = mk (mode == SequencerMode::Run ? "K5PO W3ABC EM26" : "CQ W3ABC EM26", 100);
      auto d = idle (s, {first});
      check (d.action == SingleAction::Pick && d.call == "W1AAA", label + ": picks first station");
      QsoStep step = mode == SequencerMode::Run ? s.qsoSlots ()[0].step : QsoStep::Grid;
      bool kept = true;
      for (int i = 1; i <= 2; ++i)
        {
          s.noteSingleTransmission ("W1AAA");
          d = s.processSingle ({first, next}, active ("W1AAA", step), 0, now + i * 30, "20m", "FT8");
          kept = kept && d.action == SingleAction::None;
        }
      check (kept, label + ": keeps station after 1 and 2 transmissions");
      s.noteSingleTransmission ("W1AAA");
      d = s.processSingle ({first, next}, active ("W1AAA", step), 0, now + 90, "20m", "FT8");
      if (d.action == SingleAction::Drop) d = idle (s, {first, next});
      check ((d.action == SingleAction::Pick || d.action == SingleAction::Bump) && d.call == "W3ABC",
             label + ": drops after 3 tries and moves to the next station");
    }
  for (QsoStep step : {QsoStep::Report, QsoStep::RReport, QsoStep::Grid})
    {
      MultiQsoSequencer s (1); init (s, SequencerMode::Hunt);
      auto first = mk ("CQ W3ABC EM26", 100);
      auto dx = mk ("CQ JA1ABC PM95", 11000); dx.neededDxcc = true; dx.continent = "AS";
      auto d = idle (s, {first});
      bool manual = step == QsoStep::Grid;
      if (manual) s.pinSingle ("W3ABC");
      s.noteSingleTransmission ("W3ABC");
      d = s.processSingle ({dx}, active ("W3ABC", step, manual), 0, now + 30, "20m", "FT8");
      if (step == QsoStep::Report)
        {
          // alpha11: a caller we answered with a report is kept through its tries.
          check (d.action != SingleAction::Bump && s.qsoSlots ()[0].call == "W3ABC", "caller answered with a report is not bumped, as in Multi-QSO");
        }
      else if (manual)
        {
          check (d.action == SingleAction::None, "manual QSO is not bumped");
        }
      else
        {
          check (d.action == SingleAction::None, "QSO is not bumped after a report was received");
        }
      if (manual)
        {
          for (int i = 0; i < 4; ++i) s.noteSingleTransmission ("W3ABC");
          d = s.processSingle ({}, active ("W3ABC", QsoStep::Grid, true), 0, now + 60, "20m", "FT8");
          check (d.action == SingleAction::None, "manual QSO is not dropped after 3 tries");
        }
    }
  {
    MultiQsoSequencer s (1); init (s, SequencerMode::Hunt);
    auto first = mk ("CQ W3ABC EM26", 100);
    auto dx = mk ("CQ JA1ABC PM95", 11000); dx.neededDxcc = true; dx.continent = "AS";
    idle (s, {first});
    s.noteSingleTransmission ("W3ABC");
    auto d = s.processSingle ({dx}, active ("W3ABC"), 0, now + 30, "20m", "FT8");
    check (d.action == SingleAction::Bump && d.call == "JA1ABC", "needed DXCC bumps an automatic QSO before the report stage");
  }
  {
    MultiQsoSequencer s (1); init (s, SequencerMode::Hunt);
    s.noteSessionWorked ("W1AAA", "20m", "FT4", now - 60);
    check (s.sessionLastWorked ("W1AAA", "20m", "FT4") == now - 60, "logged single QSO enters session dupe memory");
    auto d = idle (s, {mk ("CQ W1AAA FN31"), mk ("CQ W3ABC EM26")}, "FT4");
    check (d.action == SingleAction::Pick && d.call == "W3ABC", "session-logged FT4 QSO is skipped by automation");
    d = s.processSingle ({mk ("CQ W1AAA FN31")}, SingleQsoState {}, 0, now, "20m", "FT8");
    check (d.action == SingleAction::Pick && d.call == "W1AAA", "same station remains eligible on a different mode");
    s.setMaxQsos (3);
    check (s.qsoSlots ()[0].isEmpty (), "switching from 1 to 3 slots clears the single-QSO slot");
    check (s.isSessionDupe ("W1AAA", "20m", "FT4", now), "session dupe memory survives switching slot count");
  }
  std::cout << passed << " passed, " << failed << " failed\n";
  return failed ? 1 : 0;
}
