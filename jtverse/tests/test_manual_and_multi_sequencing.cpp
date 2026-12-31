// JTverse 0.1.0-alpha9 offline tests. No radio or audio device is used.
#include "jtverse/src/MultiQsoSequencer.hpp"
#include "jtverse/src/LogQueue.hpp"
#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

using namespace omnijt;
namespace {
int passed = 0, failed = 0;
const int64_t T = 1798576200;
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
  d.periodParity = 1;
  return d;
}
struct Rig {
  MultiQsoSequencer s;
  int64_t t = T;
  std::string mode;
  explicit Rig (bool manual = true, SequencerMode m = SequencerMode::Run,
                int n = 2, std::string md = "FT8") : s (n), mode (md)
  {
    s.setMyStation ("K5PO", "EM26", "NA", "United States");
    s.setMode (m);
    s.setOperatorManual (manual);
  }
  ManualAddResult add (std::string const& msg)
  {
    return s.manualAdd (mk (msg), 1, t, "20m", mode);
  }
  PeriodResult period (std::vector<DecodedInput> const& d = {})
  {
    t += mode == "FT4" ? 15 : 30;
    return s.processPeriod (d, 1, t, "20m", mode);
  }
  PeriodResult late (std::vector<DecodedInput> const& d = {})
  {
    t += 2;
    return s.processLateDecode (d, 1, t, "20m", mode);
  }
  void tx ()
  {
    for (auto const& q : s.qsoSlots ())
      if (!q.nextTxMessage.empty ()) s.noteMultiTransmission (q.nextTxMessage);
  }
  QsoSlot const& slot (int i) const { return s.qsoSlots ().at (i); }
  bool has (std::string const& c) const
  {
    for (auto const& q : s.qsoSlots ()) if (!q.isEmpty () && q.call == c) return true;
    return false;
  }
};

void twoDrops (std::string const& mode)
{
  Rig r (true, SequencerMode::Run, 2, mode);
  r.add ("CQ W1AW/4SC FM18");
  r.add ("CQ VA2PM FN25");
  check (r.slot (0).call == "W1AW/4SC" && r.slot (1).call == "VA2PM", mode + ": two manual picks occupy both slots");
  auto p = r.period ({mk ("K5PO WA2HIP -15", 1500)});
  check (p.cqMessage.empty (), mode + ": manual operation does not generate CQ");
  r.period ({mk ("K5PO WA2HIP -15", 1500), mk ("K5PO KD2QPU FN30", 1700)});
  check (r.s.waitingCalls ().size () == 2, mode + ": both callers are retained while slots are full");
  r.late ({mk ("K5PO WA2HIP -15", 1500), mk ("K5PO KD2QPU FN30", 1700)});
  check (r.s.waitingCalls ().size () == 2, mode + ": duplicate decode pass does not duplicate waiting callers");

  check (r.s.dropAndBackfill (1, r.t + 1) && r.slot (1).call == "KD2QPU",
         mode + ": first manual drop immediately promotes the farthest caller");
  check (r.slot (1).nextTxMessage == "KD2QPU K5PO -10", mode + ": promoted caller receives a report");
  check (r.s.dropAndBackfill (0, r.t + 2) && r.slot (0).call == "WA2HIP",
         mode + ": second manual drop immediately promotes the remaining caller");
  check (r.slot (0).nextTxMessage == "WA2HIP K5PO R-10", mode + ": promoted station that sent a report receives R report");
  check (r.s.waitingCalls ().empty (), mode + ": promoted callers leave the waiting queue");
}

void completion (std::string const& mode)
{
  Rig r (true, SequencerMode::Run, 3, mode);
  r.add ("CQ W1AAA FN31");
  r.add ("K5PO W2BBB FN20");
  r.add ("CQ W3CCC EM12");
  r.period ({mk ("K5PO W4DDD EN50", 2000), mk ("K5PO W5EEE DM10", 1000)});
  r.tx ();
  auto p = r.period ({mk ("K5PO W1AAA -12"), mk ("K5PO W2BBB R-08"), mk ("K5PO W3CCC -15")});
  check (r.slot (0).step == QsoStep::RReport && r.slot (0).nextTxMessage == "W1AAA K5PO R-10",
         mode + ": first slot advances from grid to R report");
  check (r.slot (1).step == QsoStep::RR73 && r.slot (1).nextTxMessage == "W2BBB K5PO RR73",
         mode + ": second slot advances independently to RR73");
  r.tx ();
  p = r.period ({mk ("K5PO W1AAA RR73"), mk ("K5PO W2BBB 73"), mk ("K5PO W3CCC RR73")});
  check (p.completed.size () == 3, mode + ": three QSOs complete in one period");
  bool live = p.completed.size () == 3;
  for (auto const& q : p.completed) live = live && q.live;
  check (live, mode + ": transmitted QSOs are marked for the real log");
  check (r.slot (0).step == QsoStep::Logged && r.slot (0).nextTxMessage == "W1AAA K5PO 73",
         mode + ": completed slot shows Logged and keeps final 73");
  r.tx ();
  p = r.late ({mk ("K5PO W1AAA RR73"), mk ("K5PO W2BBB 73"), mk ("K5PO W3CCC RR73")});
  check (p.completed.empty () && p.released.empty (), mode + ": late decode pass neither logs nor releases twice");
  check (r.slot (0).step == QsoStep::Logged, mode + ": final sign-off remains available after late decode");
  p = r.period ();
  check (p.released.size () == 3 && p.released[0].live, mode + ": next period releases all completed live QSOs to Recent");
  check (r.slot (0).call == "W4DDD" && r.slot (1).call == "W5EEE" && r.slot (2).isEmpty (),
         mode + ": released slots refill from waiting callers in priority order");
}
}

int main ()
{
  for (std::string mode : {"FT8", "FT4"})
    {
      twoDrops (mode);
      completion (mode);
    }
  {
    Rig r;
    r.add ("CQ W1AAA FN31");
    r.add ("CQ W2BBB FN20");
    auto a = r.add ("CQ W3CCC EM12");
    auto b = r.add ("CQ W4DDD EN50");
    check (a.status == ManualAddStatus::QueuedNext && b.status == ManualAddStatus::QueuedNext
           && r.s.waitingCalls ().size () == 2, "multiple manual Next picks are retained");
    r.period ({mk ("K5PO W5EEE DM10", 9000)});
    r.s.dropAndBackfill (0, r.t);
    check (r.slot (0).call == "W3CCC", "manual Next pick takes precedence over automatic callers");
    r.s.dropAndBackfill (1, r.t);
    check (r.slot (1).call == "W4DDD", "second manual Next pick is promoted on the next drop");
    r.s.dropAndBackfill (0, r.t);
    check (r.slot (0).call == "W5EEE", "automatic caller follows the manual Next picks");
  }
  {
    Rig r;
    r.add ("CQ W1AAA FN31");
    r.add ("CQ W2BBB FN20");
    auto dupe = mk ("K5PO JA1ABC PM95", 11000);
    dupe.logLastWorkedUtcSec = T - 86400;
    dupe.neededDxcc = true;
    r.s.noteSessionWorked ("W6FFF", "20m", "FT8", T - 60);
    auto cfg = r.s.priorityConfig ();
    cfg.blocklist.insert ("W7GGG");
    r.s.setPriorityConfig (cfg);
    auto dx = mk ("K5PO DL1ABC JO31", 8000);
    dx.neededDxcc = true;
    r.period ({dupe, mk ("K5PO W6FFF EN10", 12000), mk ("K5PO W7GGG FN00", 10000),
               mk ("K5PO W4DDD EN50", 9000), dx});
    check (!r.s.waitingCalls ().empty () && r.s.waitingCalls ().size () == 2,
           "log dupes, session dupes and blocked callers are not queued");
    r.s.dropAndBackfill (0, r.t);
    check (r.slot (0).call == "DL1ABC", "needed DXCC caller is promoted first");
    r.s.dropAndBackfill (1, r.t);
    check (r.slot (1).call == "W4DDD", "remaining eligible caller is promoted next");
  }
  {
    Rig r;
    r.add ("CQ W1AAA FN31");
    r.add ("CQ W2BBB FN20");
    r.period ({mk ("K5PO W3CCC EM12"), mk ("K5PO W4DDD EN50")});
    r.period ({mk ("K5PO W4DDD 73")});
    check (r.s.waitingCalls ().size () == 1, "waiting caller that signs off is removed");
    r.s.dropAndBackfill (0, r.t + 181);
    check (r.slot (0).isEmpty (), "caller not heard for more than 180 seconds is not promoted");
  }
  {
    Rig r;
    r.add ("CQ W1AAA FN31");
    r.add ("CQ W2BBB FN20");
    r.period ({mk ("K5PO W3CCC EM12")});
    r.s.processPeriod ({}, 1, r.t + 1, "40m", "FT8");
    check (r.s.waitingCalls ().empty (), "band change clears waiting callers");
  }
  for (int scenario = 0; scenario < 3; ++scenario)
    {
      bool const manual = scenario == 2;
      auto const mode = scenario == 1 ? SequencerMode::Hunt : SequencerMode::Run;
      Rig r (manual, mode);
      if (manual) r.add ("CQ K1INE EL88");
      else r.period ({mk (mode == SequencerMode::Hunt ? "CQ K1INE EL88" : "K5PO K1INE EL88")});
      check (r.slot (0).call == "K1INE" && r.slot (1).isEmpty (), "scenario " + std::to_string (scenario) + ": starts with one active slot");
      std::string const first = r.slot (0).nextTxMessage;
      if (mode == SequencerMode::Hunt)
        r.period ({mk ("CQ PT7WM HI04", 1800)});
      else
        r.late ({mk ("K5PO PT7WM HI04", 1800)});
      check (r.slot (0).call == "K1INE" && r.slot (0).nextTxMessage == first,
             "scenario " + std::to_string (scenario) + ": busy first slot is unchanged");
      check (r.slot (1).call == "PT7WM",
             manual ? "manual: caller fills the second slot while the first is busy"
                    : mode == SequencerMode::Hunt ? "Auto Call: another CQ fills the second slot while the first is busy"
                                                  : "Auto CQ: reply to CQ fills the second slot while the first is busy");
    }
  {
    Rig r (false);
    auto p = r.period ({mk ("CQ PT7WM HI04"), mk ("K5PO K1INE EL88"), mk ("K5PO KD2BAN FN30")});
    check (r.has ("K1INE") && r.has ("KD2BAN"), "Auto CQ: two replies to the same CQ fill both slots");
  }
  {
    Rig r (false, SequencerMode::Hunt);
    auto cfg = PriorityConfig::defaults ();
    cfg.prioritizeCallers = false;
    r.s.setPriorityConfig (cfg);
    r.period ({mk ("K5PO W3CCC EM12", 3000)});
    r.period ({mk ("CQ W1AAA FN31")});
    check (r.slot (0).call == "W1AAA" && r.slot (1).isEmpty (), "Auto Call does not answer unsolicited callers when prioritizeCallers is off");
  }
  {
    Rig r;
    r.add ("CQ K1INE EL88");
    r.add ("CQ W2BBB FN20");
    bool kept = true;
    for (int i = 0; i < 5; ++i)
      {
        r.period ();
        kept = kept && r.has ("K1INE");
      }
    check (kept, "manual picks remain until the operator drops them");
    r.tx ();
    check (r.s.noteExternalLog ("K1INE", "20m", "FT8", r.t + 1), "stock logging marks the matching slot logged");
    check (r.slot (0).step == QsoStep::Logged, "externally logged slot shows Logged");
    auto p = r.period ({mk ("K5PO K1INE RR73")});
    check (p.completed.empty (), "externally logged QSO is not logged again by the sequencer");
    check (!r.has ("K1INE"), "externally logged slot is released");

    Rig u;
    u.add ("K5PO W3CCC EM12");
    p = u.period ({mk ("K5PO W3CCC RR73")});
    check (p.completed.size () == 1 && !p.completed[0].live,
           "QSO completed without transmitting is not marked for the real log");
    CompletedQso d;
    d.call = "W3CCC"; d.band = "20m"; d.mode = "FT8";
    check (d.dedupeKey () == "W3CCC|20M|FT8", "legacy log queue deduplication key is unchanged");
  }
  {
    Rig r (false);
    r.period ({mk ("K5PO W1AAA FN31")});
    int const tries = r.slot (0).tries;
    r.late ({mk ("K5PO W1AAA FN31")});
    check (r.slot (0).tries == tries, "late decode pass does not count another attempt");
    r.s.noteSessionWorked ("W2BBB", "20m", "FT8", T);
    r.period ({mk ("K5PO W2BBB FN20")});
    check (!r.has ("W2BBB"), "stock-logged station is a dupe for multi-QSO automation");
  }
  {
    MultiQsoSequencer s (1);
    s.setMyStation ("K5PO", "EM26", "NA", "United States");
    auto p = s.processPeriod ({mk ("K5PO W1AAA FN31"), mk ("K5PO W2BBB FN20")}, 1, T, "20m", "FT8");
    check (p.qsoSlots[0].call != "" && s.waitingCalls ().empty (), "Max QSOs 1 keeps its single-slot behavior");
  }
  std::cout << passed << " passed, " << failed << " failed\n";
  return failed ? 1 : 0;
}
