// JTverse 0.1.0-alpha11 offline tests: kept QSOs after a report, decode-pass
// dedupe, slot card text and the finishing note. No radio or audio device.
#include "jtverse/src/MultiQsoSequencer.hpp"
#include "jtverse/src/DisplayRules.hpp"
#include <iostream>
#include <string>
#include <vector>

using namespace omnijt;
namespace {
int passed = 0, failed = 0;
void check (bool c, std::string const& d)
{
  std::cout << (c ? "  [PASS] " : "  [FAIL] ") << d << "\n";
  c ? ++passed : ++failed;
}
DecodedInput mk (std::string const& msg, int snr = -10, int hz = 1500)
{
  DecodedInput d;
  parseFt8Message (msg, d);
  d.snr = snr;
  d.freqHz = hz;
  d.country = "X";
  d.continent = "NA";
  return d;
}
int slotOf (MultiQsoSequencer const& s, std::string const& c)
{
  auto const& v = s.qsoSlots ();
  for (size_t i = 0; i < v.size (); ++i) if (!v[i].isEmpty () && v[i].call == c) return int (i);
  return -1;
}

// 2026-12-29 UTC seconds helper: 23:05:15 UTC.
int64_t utc (int h, int m, int s) { return 1798588800LL - 86400LL + h * 3600 + m * 60 + s; }

void va3wrz (bool manualMode, int maxQ)
{
  std::string const tag = std::string (manualMode ? "manual" : "auto") + " max " + std::to_string (maxQ) + ": ";
  MultiQsoSequencer s (maxQ);
  s.setMyStation ("K5PO", "EM26", "NA", "United States");
  s.setMode (SequencerMode::Run);
  s.setOperatorManual (manualMode);
  // Slot 1 is busy with another QSO so both slots are full.
  // Slot 1 holds a manual pick (pinned, never replaced), so VA3WRZ is the only
  // automatic slot a later manual pick could replace.
  s.manualAdd (mk ("CQ NA5XX EM12", -11, 900), 1, utc (23, 5, 0), "20m", "FT8");
  s.processPeriod ({mk ("K5PO VA3WRZ FN25", -9, 1400)}, 1, utc (23, 5, 45), "20m", "FT8");
  int const vi = slotOf (s, "VA3WRZ");
  check (vi >= 0, tag + "VA3WRZ placed in a slot");
  if (vi < 0) return;
  s.noteMultiTransmission (s.qsoSlots ()[vi].nextTxMessage);
  s.processPeriod ({mk ("K5PO VA3WRZ FN25", -9, 1400)}, 1, utc (23, 6, 15), "20m", "FT8");
  s.noteMultiTransmission (s.qsoSlots ()[vi].nextTxMessage);
  s.processPeriod ({mk ("K5PO VA3WRZ FN25", -9, 1400)}, 1, utc (23, 6, 45), "20m", "FT8");
  check (s.qsoSlots ()[vi].nextTxMessage == "VA3WRZ K5PO -09", tag + "slot answers VA3WRZ with -09");
  s.noteMultiTransmission ("VA3WRZ K5PO -09");   // 23:07:00 TX
  // 23:07:15: VA3WRZ still calling.
  s.processPeriod ({mk ("K5PO VA3WRZ FN25", -9, 1400)}, 1, utc (23, 7, 15), "20m", "FT8");
  // Andrew manually picks W1AW/9WI.
  auto r = s.manualAdd (mk ("CQ W1AW/9WI EM26", -5, 700), 1, utc (23, 7, 20), "20m", "FT8");
  check (slotOf (s, "VA3WRZ") == vi, tag + "VA3WRZ kept after the manual pick of W1AW/9WI");
  check (s.qsoSlots ()[vi].nextTxMessage == "VA3WRZ K5PO -09", tag + "VA3WRZ slot still sends its report");
  check (r.status != ManualAddStatus::Replaced, tag + "manual pick did not replace VA3WRZ");
  if (maxQ == 2)
    check (r.status == ManualAddStatus::QueuedNext && s.nextCall () == "W1AW/9WI", tag + "W1AW/9WI waits in Next");
  else
    check (r.status == ManualAddStatus::Added && slotOf (s, "W1AW/9WI") >= 0, tag + "W1AW/9WI takes the free third slot");
  // User drop still works.
  check (s.dropSlot (vi) && slotOf (s, "VA3WRZ") < 0, tag + "user can still drop VA3WRZ");
}

void huntPreReportStillReplaceable ()
{
  MultiQsoSequencer s (2);
  s.setMyStation ("K5PO", "EM26", "NA", "United States");
  s.setMode (SequencerMode::Hunt);
  s.processPeriod ({mk ("CQ W1AAA FN31"), mk ("CQ W2BBB FN20")}, 1, utc (23, 0, 15), "20m", "FT8");
  bool grid = true;
  for (auto const& q : s.qsoSlots ()) if (!q.isEmpty () && q.step != QsoStep::Grid) grid = false;
  auto r = s.manualAdd (mk ("CQ K7NEW DN31"), 1, utc (23, 0, 20), "20m", "FT8");
  check (grid && r.status == ManualAddStatus::Replaced, "hunt: pre-report Grid slot can still be replaced by a manual pick");
}

void dedupeRetries ()
{
  MultiQsoSequencer s (2);
  s.setMyStation ("K5PO", "EM26", "NA", "United States");
  s.setMode (SequencerMode::Run);
  s.processPeriod ({mk ("K5PO VA3WRZ FN25", -9)}, 1, utc (23, 5, 15), "20m", "FT8");
  int const vi = slotOf (s, "VA3WRZ");
  s.noteMultiTransmission (s.qsoSlots ()[vi].nextTxMessage);
  int const t0 = s.qsoSlots ()[vi].tries;
  // Same period decoded twice: early pass and final pass, both list VA3WRZ twice.
  s.processPeriod ({mk ("K5PO VA3WRZ FN25", -9), mk ("K5PO VA3WRZ FN25", -8)}, 1, utc (23, 5, 45), "20m", "FT8");
  s.processLateDecode ({mk ("K5PO VA3WRZ FN25", -9), mk ("K5PO VA3WRZ FN25", -8)}, 1, utc (23, 5, 47), "20m", "FT8");
  // The repeated grid is not a reply, so this own cycle counts exactly one retry.
  check (s.qsoSlots ()[vi].tries == t0 + 1, "duplicate decodes in one period count only one retry");
  s.noteMultiTransmission (s.qsoSlots ()[vi].nextTxMessage);
  s.processPeriod ({}, 1, utc (23, 6, 15), "20m", "FT8");
  check (s.qsoSlots ()[vi].tries == t0 + 2, "a missed reply on the next own cycle counts one more retry");
}

void dedupeDisplay ()
{
  DecodePassDeduper d;
  auto a = d.decide (1, "232445", "K5PO AK6OE -07", 1443, 3);
  check (a.action == DecodeShow::Show, "first pass decode is shown");
  auto b = d.decide (1, "232445", "K5PO AK6OE -07", 1443, 4);
  check (b.action == DecodeShow::UpdateSnr && b.previousSnr == 3 && b.bestSnr == 4, "second pass with better SNR updates in place (3 -> 4)");
  auto c = d.decide (1, "232445", "K5PO AK6OE -07", 1444, 2);
  check (c.action == DecodeShow::Suppress && c.bestSnr == 4, "third copy with worse SNR is suppressed, best kept");
  auto l = d.decide (0, "232445", "K5PO AK6OE -07", 1443, 3);
  check (l.action == DecodeShow::Show, "Band Activity tracks its own copy separately");
  auto o = d.decide (1, "232445", "K5PO AK6OE R-07", 1443, 3);
  check (o.action == DecodeShow::Show, "different message from the same station is shown");
  auto n = d.decide (1, "232500", "K5PO AK6OE -07", 1443, 1);
  check (n.action == DecodeShow::Show, "same message in the next period is shown");
}

void cardText ()
{
  QsoSlot s;
  s.call = "VA3WRZ"; s.step = QsoStep::Report; s.rptSent = "-09"; s.nextTxMessage = "VA3WRZ K5PO -09";
  check (followingTxMessage (s, "K5PO") == "VA3WRZ K5PO RR73", "card: after a report the next message is RR73");
  s.step = QsoStep::Grid; s.nextTxMessage = "W1AAA K5PO EM26"; s.call = "W1AAA";
  check (followingTxMessage (s, "K5PO") == "W1AAA K5PO -09", "card: after our grid the next message is our report");
  s.step = QsoStep::RReport;
  check (followingTxMessage (s, "K5PO") == "W1AAA K5PO 73", "card: after R-report the next message is 73");
  s.step = QsoStep::RR73;
  check (followingTxMessage (s, "K5PO").empty (), "card: no next message after RR73");
}

void finishing ()
{
  MultiQsoSequencer s (2);
  s.setMyStation ("K5PO", "EM26", "NA", "United States");
  s.setMode (SequencerMode::Run);
  s.processPeriod ({mk ("K5PO NA5XX EM12"), mk ("K5PO VA3WRZ FN25")}, 1, utc (23, 5, 15), "20m", "FT8");
  check (finishingNote (s.maxQsos (), s.effectiveMaxQsos (), s.qsoSlots ()).empty (), "no finishing note at Max QSOs 2");
  s.setMaxQsos (1);
  std::string const n = finishingNote (s.maxQsos (), s.effectiveMaxQsos (), s.qsoSlots ());
  check (s.effectiveMaxQsos () > 1 && n.rfind ("Finishing ", 0) == 0 && n.find ("QSO") != std::string::npos,
         "lowering to 1 with active QSOs shows a finishing note: " + n);
  check (n.find ("2 QSOs") != std::string::npos, "note counts the active QSOs and uses the plural: " + n);
  MultiQsoSequencer e (2);
  e.setMyStation ("K5PO", "EM26", "NA", "United States");
  e.setMaxQsos (1);
  check (finishingNote (e.maxQsos (), e.effectiveMaxQsos (), e.qsoSlots ()).empty (), "no note when nothing is active");
}
}

int main ()
{
  va3wrz (true, 2);
  va3wrz (false, 2);
  va3wrz (true, 3);
  huntPreReportStillReplaceable ();
  dedupeRetries ();
  dedupeDisplay ();
  cardText ();
  finishing ();
  std::cout << "alpha11b tests: " << passed << " passed, " << failed << " failed\n";
  return failed ? 1 : 0;
}
