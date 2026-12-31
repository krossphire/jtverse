// strip-v2: tests for the slot card display model (Qt-free).
#include "jtverse/src/StripCardModel.hpp"
#include <iostream>
using namespace omnijt;
static int passed = 0, failed = 0;
static void check (bool ok, char const* what) { if (ok) ++passed; else { ++failed; std::cout << "FAIL: " << what << "\n"; } }

static QsoSlot mk (QsoStep st) { QsoSlot s; s.step = st; s.call = "W1AAA"; s.tries = 1; s.rptSent = "-07"; return s; }

int main ()
{
  check (stripMinus ("-07") == "\xE2\x88\x92" "07", "minus sign");
  check (stripMinus ("+10") == "+10", "plus unchanged");
  check (stripHhMm (1798637820) == "1337", "hhmm 13:37");
  check (stripHhMm (0).empty (), "hhmm unset");

  { // empty slot 1 with CQ
    QsoSlot e; e.index = 0;
    auto v = slotCardView (e, "CQ K5PO EM26", 0);
    check (v.empty, "empty flag");
    check (v.txLine == "TX: CQ K5PO EM26", "empty slot 1 shows CQ");
    auto v2 = slotCardView (e, "CQ K5PO EM26", 1);
    check (v2.txLine.empty (), "empty slot 2 no CQ");
  }
  { // hunt: grid sent, awaiting reply
    auto s = mk (QsoStep::Grid); s.grid = "EM69"; s.txPendingReply = true; s.nextTxMessage = "W1AAA K5PO EM26";
    auto v = slotCardView (s, "", 0);
    check (v.boxes[0].state == BoxState::Waiting, "grid waiting");
    check (v.boxes[0].value == "EM69", "grid value");
    check (v.boxes[0].badge == "1/3", "badge on current box");
    check (v.boxes[1].state == BoxState::Pending && v.boxes[1].value.empty (), "rpt pending, no value before sent");
    check (v.boxes[1].badge.empty (), "badge only on current");
    check (v.txLine == "TX: W1AAA K5PO EM26", "tx line is the message only");
  }
  { // grid queued, not yet transmitted -> current
    auto s = mk (QsoStep::Grid); s.nextTxMessage = "W1AAA K5PO EM26";
    auto v = slotCardView (s, "", 0);
    check (v.boxes[0].state == BoxState::Current, "grid current");
    check (v.boxes[0].value.empty (), "unknown grid blank while at grid step");
  }
  { // report received -> R-Rpt current, grid skipped shows dash
    auto s = mk (QsoStep::RReport); s.rptRcvd = "-12"; s.reportSent = true; s.nextTxMessage = "W1AAA K5PO R-07";
    auto v = slotCardView (s, "", 0);
    check (v.boxes[0].state == BoxState::Done && v.boxes[0].value == "\xE2\x80\x94", "skipped grid dash");
    check (v.boxes[1].state == BoxState::Done && v.boxes[1].value == "\xE2\x88\x92" "07", "sent report shown");
    check (v.boxes[2].state == BoxState::Current && v.boxes[2].value == "R\xE2\x88\x92" "12", "received report R-12");
  }
  { // RR73 going out
    auto s = mk (QsoStep::RR73); s.grid = "EM12"; s.rptRcvd = "+03"; s.rReportSent = true; s.tries = 2;
    s.nextTxMessage = "W1AAA K5PO RR73";
    auto v = slotCardView (s, "", 0);
    check (v.boxes[3].state == BoxState::Current && v.boxes[3].value == "RR73", "RR73 current");
    check (v.boxes[3].badge == "2/3", "badge 2/3");
    check (v.boxes[2].value == "R+03", "R+03");
  }
  { // logged, courtesy RR73
    auto s = mk (QsoStep::Logged); s.logged = true; s.rr73Sent = true; s.grid = "EN80"; s.rptSent = "-03"; s.rptRcvd = "+03";
    s.nextTxMessage = "W1AAA K5PO RR73"; s.timeOffUtcSec = 1798637820;
    auto v = slotCardView (s, "", 0);
    bool allDone = true; for (auto const& b : v.boxes) allDone = allDone && b.state == BoxState::Done;
    check (allDone, "logged: all boxes done");
    check (v.boxes[3].value == "RR73", "logged RR73 token");
    check (v.boxes[4].value == "\xE2\x9C\x93 1337", "log check and time");
    check (v.boxes[3].badge.empty (), "no badge when logged");
    s.nextTxMessage.clear ();
    check (slotCardView (s, "", 0).boxes[3].value == "\xE2\x9C\x93", "logged with no courtesy: check");
    s.nextTxMessage = "W1AAA K5PO 73";
    check (slotCardView (s, "", 0).boxes[3].value == "73", "73 token");
  }
  { // last try -> failed
    auto s = mk (QsoStep::Report); s.tries = 3; s.txPendingReply = true; s.reportSent = true;
    auto v = slotCardView (s, "", 0);
    check (v.boxes[1].state == BoxState::Failed && v.boxes[1].badge == "3/3", "failed on last try");
    auto v4 = slotCardView (s, "", 0, 4);
    check (v4.boxes[1].state == BoxState::Waiting && v4.boxes[1].badge == "3/4", "max tries respected");
  }
  { // paused: no badge
    auto s = mk (QsoStep::Report); s.paused = true;
    auto v = slotCardView (s, "", 0);
    check (v.boxes[1].badge.empty (), "paused no badge");
    check (v.txLine == "Paused (right-click to resume)", "paused line");
  }
  std::cout << "strip_v2_model_test: " << passed << " passed, " << failed << " failed\n";
  return failed ? 1 : 0;
}
