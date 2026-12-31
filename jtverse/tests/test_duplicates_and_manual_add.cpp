// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// alpha4 offline tests.

#include "jtverse/src/MultiQsoSequencer.hpp"
#include "jtverse/src/DuplicateRules.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace omnijt;

namespace {
int g_passed = 0, g_failed = 0;
void check (bool c, std::string const& d)
{
  if (c) { ++g_passed; std::cout << "  [PASS] " << d << "\n"; }
  else { ++g_failed; std::cout << "  [FAIL] " << d << "\n"; }
}
DecodedInput mk (std::string const& msg, int snr = -10)
{
  DecodedInput d;
  parseFt8Message (msg, d);
  d.snr = snr;
  return d;
}
std::vector<std::string> calls (MultiQsoSequencer const& s)
{
  std::vector<std::string> v;
  for (auto const& q : s.qsoSlots ()) v.push_back (q.isEmpty () ? "" : q.call);
  return v;
}
bool has (MultiQsoSequencer const& s, std::string const& c)
{
  for (auto const& q : s.qsoSlots ()) if (!q.isEmpty () && q.call == c) return true;
  return false;
}
int slotOf (MultiQsoSequencer const& s, std::string const& c)
{
  for (auto const& q : s.qsoSlots ()) if (!q.isEmpty () && q.call == c) return q.index;
  return -1;
}
void setup (MultiQsoSequencer& s, SequencerMode m = SequencerMode::Run)
{
  s.setMyStation ("K5PO", "EM26", "NA", "United States");
  s.setMode (m);
}
// Complete a Run QSO with call: caller grid, report, RR73.
void completeRun (MultiQsoSequencer& s, std::string const& call, int64_t t, std::string const& band = "20m")
{
  s.processPeriod ({mk ("K5PO " + call + " FN31")}, 0, t, band, "FT8");
  s.processPeriod ({mk ("K5PO " + call + " -10")}, 0, t + 30, band, "FT8");
  s.processPeriod ({mk ("K5PO " + call + " RR73")}, 0, t + 60, band, "FT8");
}
int64_t const T0 = 1798500000; // arbitrary UTC
int64_t const H = 3600, D = 86400;
} // namespace

int main ()
{
  std::cout << "=== JTverse 0.1.0-alpha4 offline tests ===\n";

  std::cout << "\nExact callsign matching\n";
  check (normalizeCall ("K1ABC/P") == "K1ABC/P", "K1ABC/P keeps /P");
  check (normalizeCall ("K1ABC/QRP") == "K1ABC/QRP", "K1ABC/QRP keeps /QRP");
  check (normalizeCall ("VE3/K1ABC") == "VE3/K1ABC", "VE3/K1ABC keeps prefix");
  check (normalizeCall ("k1abc") == "K1ABC", "lower case -> K1ABC");
  check (normalizeCall ("<K1ABC>") == "K1ABC", "<K1ABC> -> K1ABC");
  check (normalizeCall ("<PJ4/K1ABC>") == "PJ4/K1ABC", "<PJ4/K1ABC> -> PJ4/K1ABC");
  check (normalizeCall ("W1AW/4") == "W1AW/4", "W1AW/4 keeps /4");
  check (normalizeCall ("DL/K5PO/P") == "DL/K5PO/P", "DL/K5PO/P kept");
  check (normalizeCall ("  JA1ABC ") == "JA1ABC", "whitespace trimmed");
  check (normalizeCall ("<...>") == "...", "unresolved hash <...> stays distinct");

  std::cout << "\nDupe window choices and default\n";
  check (MultiQsoSequencer (1).dupeWindowDays () == 30, "default automation dupe window is 30 days");
  check (sanitizeDupeWindowDays (5) == 30, "invalid ini value falls back to 30");
  check (sanitizeDupeWindowDays (0) == 0, "0 (Never) is a valid choice");
  auto ch = dupeWindowChoices ();
  check (ch.size () == 9 && ch.front () == 1 && ch.back () == 0, "choices 1,2,3,7,30,60,90,365,Never");
  check (dupeWindowLabel (0) == "Never (anytime in log)" && dupeWindowLabel (7) == "1 week", "labels");

  std::cout << "\nRolling window boundaries (session memory, Run)\n";
  struct Case { int days; int64_t dt; bool dupe; std::string name; };
  std::vector<Case> cases = {
    {1, 23 * H + 59 * 60, true, "1 day: 23h59m later is a dupe"},
    {1, 24 * H + 60, false, "1 day: 24h01m later is allowed"},
    {7, 7 * D - 60, true, "7 days: 6d 23h59m later is a dupe"},
    {7, 7 * D + 60, false, "7 days: 7d 0h01m later is allowed"},
    {30, 25 * H, true, "30 days (default): 25h later is still a dupe"},
    {30, 30 * D - 60, true, "30 days: 29d 23h59m later is a dupe"},
    {30, 30 * D + 60, false, "30 days: 30d 0h01m later is allowed"},
    {365, 365 * D - 60, true, "365 days: 1 min inside is a dupe"},
    {365, 365 * D + 60, false, "365 days: 1 min outside is allowed"},
    {0, 5 * 365 * D, true, "Never (anytime in log): 5 years later is still a dupe"},
  };
  for (auto const& c : cases)
    {
      MultiQsoSequencer seq (1);
      setup (seq);
      seq.setDupeWindowDays (c.days);
      completeRun (seq, "W1AAA", T0);
      int64_t const done = T0 + 60;
      seq.processPeriod ({}, 0, done + 30, "20m", "FT8"); // release logged slot
      auto r = seq.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, done + c.dt, "20m", "FT8");
      bool picked = has (seq, "W1AAA");
      check (picked != c.dupe, c.name);
      (void) r;
    }
  // Different prefixes/suffixes are different stations for the session dupe gate.
  for (std::string const variant : {"K1ABC/P", "K1ABC/QRP", "VE3/K1ABC"})
    {
      MultiQsoSequencer seq (2);
      setup (seq);
      completeRun (seq, "K1ABC", T0);
      seq.processPeriod ({}, 0, T0 + 90, "20m", "FT8");
      seq.processPeriod ({mk ("K5PO " + variant + " FN31"), mk ("K5PO K1ABC FN31")}, 0, T0 + 600, "20m", "FT8");
      check (has (seq, variant) && !has (seq, "K1ABC"), "session: " + variant + " is not a dupe of worked K1ABC, exact K1ABC still is");
    }
  {
    MultiQsoSequencer seq (1);
    setup (seq);
    check (!seq.isSessionDupe ("K1ABC", "20m", "FT8", T0), "unworked call is not a session dupe");
    WorkedIndex exact;
    exact.note ("<k1abc/p>", "20m", "FT8", T0);
    check (exact.lastWorked ("K1ABC/P", "20m", "FT8") == T0, "exact match is case-insensitive and strips hash brackets");
  }
  // Imported log timestamp path, exact call.
  {
    WorkedIndex idx;
    int64_t const t = adifUtc ("20261201", "183000");
    check (t > 0, "ADIF qso_date + time_on parsed");
    idx.note ("VE3/K1ABC", "20m", "FT8", t);
    check (idx.lastWorked ("<ve3/k1abc>", "20M", "ft8") == t, "log index: exact VE3/K1ABC found, case-insensitive, hash brackets stripped");
    check (idx.lastWorked ("K1ABC", "20m", "FT8") == -1 && idx.lastWorked ("K1ABC/P", "20m", "FT8") == -1
           && idx.lastWorked ("K1ABC/QRP", "20m", "FT8") == -1,
           "log index: VE3/K1ABC does not match K1ABC, K1ABC/P or K1ABC/QRP");
    idx.note ("K1ABC", "20m", "FT8", t);
    check (idx.lastWorked ("K1ABC", "40m", "FT8") == -1, "log index: other band not matched");
    check (idx.dupeWorkedAt ("K1ABC", "20m", "FT8", t + 29 * D, 30) == t, "log index: 29 days later inside 30-day window");
    check (idx.dupeWorkedAt ("K1ABC", "20m", "FT8", t + 31 * D, 30) == -1, "log index: 31 days later outside 30-day window");
    check (idx.dupeWorkedAt ("K1ABC", "20m", "FT8", t + 900 * D, 0) == t, "log index: Never counts a QSO 900 days later");
    idx.note ("K1ABC", "20m", "FT8", t - 500);
    check (idx.lastWorked ("K1ABC", "20m", "FT8") == t, "log index keeps the latest QSO time");

    MultiQsoSequencer seq (1);
    setup (seq);
    auto d = mk ("K5PO K1ABC FN31");
    d.logLastWorkedUtcSec = t;
    seq.processPeriod ({d, mk ("K5PO W2BBB FN31")}, 0, t + 10 * D, "20m", "FT8");
    check (!has (seq, "K1ABC") && has (seq, "W2BBB"), "auto gate: log QSO 10 days ago blocks K1ABC with 30-day window");
    MultiQsoSequencer s2 (1);
    setup (s2);
    s2.processPeriod ({d, mk ("K5PO W2BBB FN31")}, 0, t + 31 * D, "20m", "FT8");
    check (has (s2, "K1ABC"), "auto gate: log QSO 31 days ago allowed with 30-day window");
    MultiQsoSequencer s3 (1);
    setup (s3);
    s3.setDupeWindowDays (0);
    s3.processPeriod ({d, mk ("K5PO W2BBB FN31")}, 0, t + 900 * D, "20m", "FT8");
    check (!has (s3, "K1ABC") && has (s3, "W2BBB"), "auto gate: Never blocks a log QSO 900 days ago");
    // Needed DXCC dupe cannot bump.
    MultiQsoSequencer s4 (1);
    setup (s4);
    s4.processPeriod ({mk ("K5PO W2BBB FN31")}, 0, t + D, "20m", "FT8");
    auto dx = d; dx.neededDxcc = true;
    auto rb = s4.processPeriod ({dx}, 0, t + 2 * D, "20m", "FT8");
    check (has (s4, "W2BBB") && rb.bumpedCalls.empty (), "auto gate: needed-DXCC dupe inside window cannot bump");
  }

  std::cout << "\nManual click-to-add: pinning, replace, Next\n";
  {
    MultiQsoSequencer seq (3);
    setup (seq);
    // rx parity 0 -> our TX parity 1
    seq.processPeriod ({mk ("K5PO W1AAA FN31"), mk ("K5PO W2BBB FN31")}, 0, T0, "20m", "FT8");
    auto m = mk ("CQ K3CCC FN20");
    auto r = seq.manualAdd (m, 0, T0 + 1, "20m", "FT8");
    int const si = slotOf (seq, "K3CCC");
    check (r.status == ManualAddStatus::Added && si >= 0, "manual pick goes into the next empty slot");
    check (si >= 0 && seq.qsoSlots ()[si].pinned, "manually added slot is pinned");

    // Fill all three, then a needed DXCC must not bump the pinned one.
    seq.processPeriod ({mk ("K5PO W4DDD FN31")}, 0, T0 + 30, "20m", "FT8");
    check (has (seq, "K3CCC"), "pinned slot survives later periods");
  }
  {
    // Pinned slot is never auto-bumped, even by a needed DXCC.
    MultiQsoSequencer seq (2);
    setup (seq);
    auto p = mk ("CQ K9PIN EN52");
    seq.manualAdd (p, 0, T0, "20m", "FT8");
    seq.processPeriod ({mk ("K5PO W2BBB FN31")}, 0, T0 + 30, "20m", "FT8");
    auto dx = mk ("K5PO 3Y0X JD15"); dx.neededDxcc = true;
    seq.processPeriod ({dx}, 0, T0 + 60, "20m", "FT8");
    check (has (seq, "K9PIN"), "needed DXCC does not bump a pinned slot");
  }
  {
    // Full: replace least-advanced automatic pre-report slot.
    MultiQsoSequencer seq (2);
    setup (seq);
    seq.processPeriod ({mk ("K5PO W1AAA FN31"), mk ("K5PO W2BBB FN31")}, 0, T0, "20m", "FT8");
    // advance W1AAA to RReport
    seq.processPeriod ({mk ("K5PO W1AAA -05")}, 0, T0 + 30, "20m", "FT8");
    auto m = mk ("CQ K7NEW DN31");
    auto r = seq.manualAdd (m, 0, T0 + 31, "20m", "FT8");
    // alpha11: W2BBB called us and we answered with a report, so it is kept.
    check (r.status == ManualAddStatus::QueuedNext && has (seq, "W2BBB") && !has (seq, "K7NEW"),
           "all full: slots that answered callers with a report are kept; manual pick waits in Next");
    check (has (seq, "W1AAA"), "slot at R-report kept");
  }
  {
    // Full, nothing replaceable: waits in Next, then takes freed slot.
    MultiQsoSequencer seq (2);
    setup (seq);
    seq.manualAdd (mk ("CQ K1PAA FN31"), 0, T0, "20m", "FT8");
    seq.manualAdd (mk ("CQ K2PBB FN31"), 0, T0, "20m", "FT8");
    auto r = seq.manualAdd (mk ("CQ K3NCC FN31"), 0, T0, "20m", "FT8");
    check (r.status == ManualAddStatus::QueuedNext && seq.hasNext () && seq.nextCall () == "K3NCC",
           "all full with only pinned slots: pick waits in Next");
    seq.dropSlot (0);
    seq.processPeriod ({}, 0, T0 + 30, "20m", "FT8");
    check (!seq.hasNext () && has (seq, "K3NCC"), "Next moves into the first slot that frees up");
    int const i = slotOf (seq, "K3NCC");
    check (i >= 0 && seq.qsoSlots ()[i].pinned, "promoted Next station is pinned");
  }
  {
    // Drag onto a card targets that slot.
    MultiQsoSequencer seq (3);
    setup (seq);
    seq.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, T0, "20m", "FT8");
    auto r = seq.manualAdd (mk ("CQ K4DRG FN31"), 0, T0, "20m", "FT8", 2);
    check (r.status == ManualAddStatus::Added && r.slot == 2 && seq.qsoSlots ()[2].call == "K4DRG", "drag onto card 3 puts the station in slot 3");
    auto r2 = seq.manualAdd (mk ("CQ K5DRG FN31"), 0, T0, "20m", "FT8", 2);
    check (r2.status == ManualAddStatus::Replaced && seq.qsoSlots ()[2].call == "K5DRG", "drag onto an occupied card replaces that slot");
  }
  {
    // Already active.
    MultiQsoSequencer seq (2);
    setup (seq);
    seq.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, T0, "20m", "FT8");
    auto r0 = seq.manualAdd (mk ("CQ <W1AAA> FN31"), 0, T0, "20m", "FT8");
    check (r0.status == ManualAddStatus::AlreadyActive, "manual pick of the exact station already in a slot is ignored");
    auto r = seq.manualAdd (mk ("CQ W1AAA/P FN31"), 0, T0, "20m", "FT8");
    check (r.status == ManualAddStatus::Added && has (seq, "W1AAA/P"), "manual pick of W1AAA/P adds a separate station while W1AAA is active");
  }

  std::cout << "\nCycle wait\n";
  {
    MultiQsoSequencer seq (2);
    setup (seq);
    seq.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, T0, "20m", "FT8"); // slots TX on odd (1)
    int const locked = seq.lockedTxParity ();
    check (locked == 1, "active slot TX parity is odd");
    auto r = seq.manualAdd (mk ("CQ K6CYC FN31"), 1, T0, "20m", "FT8"); // heard odd -> TX even
    check (r.status == ManualAddStatus::CycleWait && seq.hasNext () && seq.nextWaitingForCycle (),
           "other TX cycle while slots active: waits in Next with cycle flag");
    check (!has (seq, "K6CYC"), "cycle-waiting station not placed");
    seq.processPeriod ({}, 1, T0 + 15, "20m", "FT8");
    check (seq.hasNext () && !has (seq, "K6CYC"), "still waiting while the odd slot is active");
    seq.dropSlot (slotOf (seq, "W1AAA"));
    seq.processPeriod ({}, 0, T0 + 45, "20m", "FT8");
    check (!seq.hasNext () && has (seq, "K6CYC"), "cycle-waiting station starts when active slots finish");
  }
  {
    // No active slots: strip switches cycle.
    MultiQsoSequencer seq (2);
    setup (seq);
    auto r = seq.manualAdd (mk ("CQ K6CYC FN31"), 1, T0, "20m", "FT8");
    check (r.status == ManualAddStatus::Added && seq.qsoSlots ()[r.slot].txParity == 0,
           "no active slots: manual pick is placed and sets its own cycle");
  }

  std::cout << "\nDrop and pause\n";
  {
    MultiQsoSequencer seq (2);
    setup (seq);
    seq.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, T0, "20m", "FT8");
    int const i = slotOf (seq, "W1AAA");
    check (seq.togglePauseSlot (i) && seq.qsoSlots ()[i].paused, "pause marks the slot");
    for (int k = 0; k < 5; ++k) seq.processPeriod ({}, 0, T0 + 30 * (k + 1), "20m", "FT8");
    check (has (seq, "W1AAA"), "paused slot is not dropped by the retry limit");
    check (seq.togglePauseSlot (i) && !seq.qsoSlots ()[i].paused, "resume clears pause");
    check (seq.dropSlot (i) && !has (seq, "W1AAA"), "drop clears the slot");
  }

  std::cout << "\nManual dupe: fixed 24 h window, two-click arm\n";
  {
    // Mirrors MainWindow::jtverseManualPickLine decision.
    auto manualNeedsArm = [] (int64_t last, int64_t now) { return last >= 0 && withinDupeWindow (last, now, 1); };
    MultiQsoSequencer seq (2);
    setup (seq);   // auto window default 30 days
    int64_t const last = T0;
    check (seq.dupeWindowDays () == 30, "auto window is 30 days for this test");
    check (manualNeedsArm (last, T0 + 23 * H), "manual click at 23 h: dupe, needs the two-click arm");
    check (!manualNeedsArm (last, T0 + 25 * H), "manual click at 25 h: added immediately, no warning");
    check (withinDupeWindow (last, T0 + 25 * H, seq.dupeWindowDays ()), "at 25 h automation still treats it as a dupe (30-day window)");

    DupeArm arm;
    check (arm.click ("JA1ABC", T0) == DupeArm::Result::Armed, "first double-click on a dupe arms only");
    check (arm.click ("<ja1abc>", T0 + 10) == DupeArm::Result::Confirmed, "second double-click on the same exact call within 30 s confirms");
    check (!arm.armed (T0 + 11), "arm cleared after confirm");
    arm.click ("JA1ABC", T0 + 100);
    check (arm.click ("JA1ABC", T0 + 131) == DupeArm::Result::Armed, "second click after 30 s timeout re-arms instead of confirming");
    arm.reset ();
    arm.click ("JA1ABC", T0 + 200);
    arm.reset ();   // another click
    check (arm.click ("JA1ABC", T0 + 205) == DupeArm::Result::Armed, "another click resets the arm");
    arm.click ("JA1ABC", T0 + 300);
    check (arm.click ("W1XYZ", T0 + 305) == DupeArm::Result::Armed && arm.armedCall () == "W1XYZ", "double-click on a different dupe arms that one");

    // Confirmed manual dupe is accepted and tagged.
    auto d = mk ("CQ JA1ABC PM95");
    d.logLastWorkedUtcSec = T0;
    auto r = seq.manualAdd (d, 0, T0 + 23 * H, "20m", "FT8", -1, true);
    int const i = slotOf (seq, "JA1ABC");
    check (r.status == ManualAddStatus::Added && i >= 0 && seq.qsoSlots ()[i].manualDupe, "confirmed manual dupe is added with the DUPE tag");
    // Automation still never picks it.
    MultiQsoSequencer s2 (2);
    setup (s2);
    s2.processPeriod ({d}, 0, T0 + 23 * H, "20m", "FT8");
    check (!has (s2, "JA1ABC"), "automation never picks the dupe");
  }

  std::cout << "\nRecent row\n";
  {
    RecentList rl;
    for (int i = 0; i < 8; ++i)
      {
        RecentEntry e;
        e.call = "K" + std::to_string (i) + "AAA";
        e.band = "20m";
        e.timeUtcSec = T0 + i * 60;
        e.newDxcc = (i == 7);
        rl.add (e);
      }
    auto c6 = rl.chips (6);
    check (c6.size () == 6, "Recent stores at most 6");
    check (c6.front ().call == "K7AAA" && c6.back ().call == "K2AAA", "newest on the left, oldest kept is K2AAA");
    check (rl.chips (3).size () == 3 && rl.chips (3).front ().call == "K7AAA", "chip count 3 shows the 3 newest");
    check (rl.chips (9).size () == 6 && rl.chips (1).size () == 3, "chip count clamped to 3..6");
    check (rl.sessionQsos () == 8 && rl.sessionNewDxcc () == 1, "session count includes QSOs scrolled out of the list");
    check (rl.findChip ("<k6aaa>", 6) == 1 && rl.findChip ("N0NONE", 6) == -1, "dupe flash finds the matching chip by exact call, case-insensitive");
    check (rl.findChip ("K6AAA/P", 6) == -1 && rl.findChip ("K6AAA/QRP", 6) == -1 && rl.findChip ("VE3/K6AAA", 6) == -1,
           "dupe flash does not match prefixed or suffixed variants");
  }
  {
    // Logged card held one period, then released to Recent.
    MultiQsoSequencer seq (2);
    setup (seq);
    seq.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, T0, "20m", "FT8");
    seq.processPeriod ({mk ("K5PO W1AAA -10")}, 0, T0 + 30, "20m", "FT8");
    auto rc = seq.processPeriod ({mk ("K5PO W1AAA RR73")}, 0, T0 + 60, "20m", "FT8");
    check (rc.completed.size () == 1 && rc.released.empty () && has (seq, "W1AAA"), "Logged card stays for one period");
    auto rn = seq.processPeriod ({}, 0, T0 + 90, "20m", "FT8");
    check (rn.released.size () == 1 && rn.released[0].call == "W1AAA" && !has (seq, "W1AAA"), "next period: QSO released to Recent and slot freed");
  }

  std::cout << "\nCQ POTA exemption and 2 h guard\n";
  {
    check (kPotaGuardSeconds == 7200, "POTA guard is a constant 2 hours");
    for (int hours : {3, 1})
      {
        // Imported log, Hunt mode.
        MultiQsoSequencer h (1);
        setup (h, SequencerMode::Hunt);
        auto d = mk ("CQ POTA K8PARK EN52");
        d.logLastWorkedUtcSec = T0;
        h.processPeriod ({d}, 0, T0 + hours * H, "20m", "FT8");
        check (has (h, "K8PARK") == (hours == 3),
               std::string ("Hunt: CQ POTA station worked ") + std::to_string (hours) + " h ago (log) is "
               + (hours == 3 ? "allowed" : "skipped") + " by automation");

        // Session memory, Run mode.
        MultiQsoSequencer r (1);
        setup (r);
        r.noteCq (mk ("CQ POTA K8PARK EN52"));
        completeRun (r, "K8PARK", T0);
        r.processPeriod ({}, 0, T0 + 90, "20m", "FT8");
        r.processPeriod ({mk ("K5PO K8PARK EN52")}, 0, T0 + 60 + hours * H, "20m", "FT8");
        check (has (r, "K8PARK") == (hours == 3),
               std::string ("Run: station whose most recent CQ was CQ POTA, worked ") + std::to_string (hours)
               + " h ago (session), is " + (hours == 3 ? "allowed" : "skipped"));
      }
    {
      MultiQsoSequencer h (1);
      setup (h, SequencerMode::Hunt);
      h.setDupeWindowDays (0);
      auto plain = mk ("CQ K8PARK EN52");
      plain.logLastWorkedUtcSec = T0;
      h.processPeriod ({mk ("CQ POTA K8PARK EN52")}, 0, T0 + 10, "20m", "FT8");
      h.reset ();
      h.processPeriod ({plain}, 0, T0 + 3 * H, "20m", "FT8");
      check (!has (h, "K8PARK"), "a later plain CQ removes the POTA exemption");
      auto sota = mk ("CQ SOTA K8PARK EN52");
      sota.logLastWorkedUtcSec = T0;
      check (!h.isPotaStation (sota), "CQ SOTA is not exempt");
      auto p = mk ("CQ POTA K7PARK EN52");
      p.logLastWorkedUtcSec = T0;
      h.processPeriod ({p}, 0, T0 + 3 * H, "20m", "FT8");
      check (has (h, "K7PARK"), "CQ POTA is exempt even when the automation window is Never");
      check (h.autoDupe (p, T0, T0 + H) && !h.autoDupe (p, T0, T0 + 3 * H), "WORKED tag follows the POTA guard");

      auto sim = mk ("CQ POTA K6PARK EN52");
      sim.toCall = "K5PO";
      sim.kind = MessageKind::Grid;
      MultiQsoSequencer r (1);
      setup (r);
      sim.logLastWorkedUtcSec = T0;
      r.processPeriod ({sim}, 0, T0 + 3 * H, "20m", "FT8");
      check (has (r, "K6PARK"), "simulated Run caller that sent CQ POTA keeps the exemption");
    }
    {
      MultiQsoSequencer m (3);
      setup (m);
      DupeArm arm;
      auto click = [&] (DecodedInput const& d, int64_t last, int64_t now) {
        if (m.manualNeedsDupeArm (d, last, now)) { arm.click (d.fromCall, now); return false; }
        arm.reset ();
        return m.manualAdd (d, 0, now, "20m", "FT8").status == ManualAddStatus::Added;
      };
      auto p = mk ("CQ POTA K8PARK EN52");
      check (click (p, T0, T0 + H) && !arm.armed (T0 + H), "manual click on a CQ POTA station worked 1 h ago goes straight in");
      check (!m.qsoSlots ()[0].manualDupe, "manual POTA pick has no DUPE tag");
      m.noteCq (mk ("CQ POTA K7PARK EN52"));
      check (click (mk ("K5PO K7PARK EN52"), T0, T0 + H) && !arm.armed (T0 + H),
             "manual click on a station whose most recent CQ was CQ POTA goes straight in");
      check (!click (mk ("CQ K5PARK EN52"), T0, T0 + H) && arm.armed (T0 + H), "manual click on a non-POTA dupe still arms");

      WorkedIndex idx;
      idx.note ("K1ABC", "20m", "FT8", T0);
      for (std::string const v : {"K1ABC/P", "K1ABC/QRP", "VE3/K1ABC"})
        {
          auto c = mk ("CQ " + v + " FN31");
          check (!m.manualNeedsDupeArm (c, idx.lastWorked (v, "20m", "FT8"), T0 + H), "manual click on " + v + " does not arm after working K1ABC");
        }
      check (m.manualNeedsDupeArm (mk ("CQ K1ABC FN31"), idx.lastWorked ("k1abc", "20m", "FT8"), T0 + H),
             "manual click on exact K1ABC still arms");
    }
  }

  std::cout << "\nRelative time wording\n";
  check (relativeAgo (T0, T0 + 4 * H + 60) == "4 hours ago", "4 hours ago");
  check (relativeAgo (T0, T0 + 60) == "1 minute ago", "1 minute ago");
  check (relativeAgo (T0, T0 + 3 * D) == "3 days ago", "3 days ago");
  check (utcHhMm (T0).size () == 5, "UTC HH:MM");

  std::cout << "\nSummary: " << g_passed << " passed, " << g_failed << " failed\n";
  return g_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
