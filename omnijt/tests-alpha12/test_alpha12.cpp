// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// alpha12 unit tests: QSY slot clearing (item 3), stock-style RR73 logging (item 4),
// Log and Move On (item 5), startup geometry/state guards (item 6), late-pass SNR sync (item 7).

#include "omnijt/MultiQsoSequencer.hpp"
#include "omnijt/LogQueue.hpp"
#include "omnijt/Alpha11Ui.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace omnijt;

static int g_pass = 0;
static int g_fail = 0;

static void check (bool cond, char const * msg)
{
  if (cond)
    {
      ++g_pass;
    }
  else
    {
      ++g_fail;
      std::fprintf (stderr, "FAIL: %s\n", msg);
    }
}

static DecodedInput makeDecode (std::string const& raw, int snr, int freqHz, int parity)
{
  DecodedInput d;
  d.rawMessage = raw;
  parseFt8Message (raw, d);
  d.snr = snr;
  d.freqHz = freqHz;
  d.periodParity = parity;
  d.continent = "NA";
  d.country = "United States";
  return d;
}

static void testItem3_QsyClearsSlots ()
{
  MultiQsoSequencer seq (3);
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMode (SequencerMode::Run);

  // First complete a QSO so sessionWorked_ has a real entry.
  seq.noteSessionWorked ("K1DONE", "40m", "FT8", 10000);

  // Fill two slots and queue a Next manual pick.
  auto d1 = makeDecode ("K5PO W1AAA EM10", -8, 1200, 0);
  auto d2 = makeDecode ("K5PO W2BBB EM20", -5, 1400, 0);
  auto r1 = seq.processPeriod ({d1, d2}, 0, 10015, "40m", "FT8");
  check (seq.hasActiveSlots (), "item3: slots active before QSY");

  auto d3 = makeDecode ("CQ W3CCC FN20", -10, 1600, 0);
  auto d4 = makeDecode ("CQ W4DDD EN52", -12, 1800, 0);
  seq.manualAdd (d3, 0, 10016, "40m", "FT8");
  seq.manualAdd (d4, 0, 10017, "40m", "FT8");
  check (seq.hasNext (), "item3: Next queue populated before QSY");

  // QSY: clear all active slots and queues without logging unfinished QSOs.
  auto qsyDone = seq.clearActiveForQsy (10018, "40m", "FT8");
  check (qsyDone.empty (), "item3: unfinished QSOs are not logged on QSY");
  check (!seq.hasActiveSlots (), "item3: no active slots after QSY");
  check (!seq.hasNext (), "item3: Next queue empty after QSY");
  check (seq.heldLoggedQsos ().empty (), "item3: heldLogged empty after QSY");
  check (seq.sessionLastWorked ("W1AAA", "40m", "FT8") < 0, "item3: unfinished W1AAA not marked worked");
  check (seq.sessionLastWorked ("W2BBB", "40m", "FT8") < 0, "item3: unfinished W2BBB not marked worked");
  check (seq.sessionLastWorked ("K1DONE", "40m", "FT8") == 10000, "item3: previously logged K1DONE preserved in sessionWorked");
}

static void testItem4_StockLoggingAtRr73_Kn4vtx ()
{
  MultiQsoSequencer seq (2);
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMode (SequencerMode::Run);
  seq.setMaxTries (3);

  std::vector<std::string> evTypes;
  seq.setEventCallback ([&] (SequencerEventInfo const& ev) {
    evTypes.push_back (ev.type);
  });

  // Period 0 (RX even): KN4VTX calls us with grid EM60 at -09 dB.
  auto p0 = seq.processPeriod ({makeDecode ("K5PO KN4VTX EM60", -9, 1000, 0)}, 0, 20000, "80m", "FT8");
  check (p0.qsoSlots[0].call == "KN4VTX" && p0.qsoSlots[0].step == QsoStep::Report, "item4: KN4VTX at Report");
  check (p0.completed.empty (), "item4: not logged at Report");
  seq.noteMultiTransmission ("KN4VTX K5PO -09");

  // Period 1 (RX even): KN4VTX sends R-16. We prepare RR73 (not transmitted yet).
  auto p1 = seq.processPeriod ({makeDecode ("K5PO KN4VTX R-16", -12, 1000, 0)}, 0, 20030, "80m", "FT8");
  check (p1.qsoSlots[0].step == QsoStep::RR73 && p1.qsoSlots[0].nextTxMessage == "KN4VTX K5PO RR73", "item4: KN4VTX moved to RR73");
  check (p1.completed.empty (), "item4: not logged until RR73 actually transmitted");

  // We transmit RR73!
  seq.noteMultiTransmission ("KN4VTX K5PO RR73");

  // Period 2 (RX even): KN4VTX did not copy our RR73 and repeats R-16.
  auto p2 = seq.processPeriod ({makeDecode ("K5PO KN4VTX R-16", -13, 1000, 0)}, 0, 20060, "80m", "FT8");
  check (p2.completed.size () == 1, "item4: KN4VTX logged immediately after RR73 transmitted");
  check (p2.completed[0].call == "KN4VTX" && p2.completed[0].rptSent == "-09" && p2.completed[0].rptRcvd == "-16"
         && p2.completed[0].grid == "EM60" && p2.completed[0].live, "item4: KN4VTX CompletedQso fields exact");
  check (seq.sessionLastWorked ("KN4VTX", "80m", "FT8") == 20060, "item4: KN4VTX marked worked in session");
  // Courtesy RR73 continues on try 2.
  check (p2.qsoSlots[0].step == QsoStep::RR73 && p2.qsoSlots[0].tries == 2 && p2.qsoSlots[0].logged, "item4: courtesy RR73 try 2");
  seq.noteMultiTransmission ("KN4VTX K5PO RR73");

  // Period 3 (RX even): KN4VTX repeats R-16 again -> try 3, NO double-log.
  auto p3 = seq.processPeriod ({makeDecode ("K5PO KN4VTX R-16", -14, 1000, 0)}, 0, 20090, "80m", "FT8");
  check (p3.completed.empty (), "item4: no double-log on courtesy try 3");
  check (p3.qsoSlots[0].tries == 3, "item4: courtesy RR73 try 3");
  seq.noteMultiTransmission ("KN4VTX K5PO RR73");

  // Period 4 (RX even): KN4VTX repeats R-16 again -> slot frees cleanly, NO abandon, released to Recent, NOT re-picked!
  auto p4 = seq.processPeriod ({makeDecode ("K5PO KN4VTX R-16", -14, 1000, 0)}, 0, 20120, "80m", "FT8");
  check (p4.completed.empty (), "item4: no double-log when courtesy tries finish");
  check (p4.droppedCalls.empty (), "item4: courtesy finish is not an abandon/drop");
  check (p4.released.size () == 1 && p4.released[0].call == "KN4VTX", "item4: released to Recent");
  check (p4.qsoSlots[0].isEmpty (), "item4: slot freed and KN4VTX NOT re-picked");

  bool sawAbandon = false;
  for (auto const& t : evTypes) if (t == "abandon") sawAbandon = true;
  check (!sawAbandon, "item4: no abandon event emitted for logged QSO");

  // Verify LogQueue 2 s spacing + pending_live_qsos.tsv only holds completed live QSOs.
  LogQueue lq;
  check (lq.enqueue (p2.completed[0]), "item4: LogQueue accepts completed live QSO");
  CompletedQso q2 = p2.completed[0];
  q2.call = "N5TEST";
  check (lq.enqueue (q2), "item4: LogQueue accepts second QSO");
  CompletedQso out;
  check (lq.pollReady (10000, out) && out.call == "KN4VTX", "item4: first QSO flushes immediately");
  check (!lq.pollReady (11500, out), "item4: 2 s spacing holds second QSO at 1.5 s");
  check (lq.pollReady (12000, out) && out.call == "N5TEST", "item4: second QSO flushes at 2.0 s");
}

static void testItem4_NoDoubleLogWhen73Arrives ()
{
  MultiQsoSequencer seq (2);
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMode (SequencerMode::Run);

  seq.processPeriod ({makeDecode ("K5PO AA1BB FN42", -5, 1100, 0)}, 0, 30000, "20m", "FT8");
  seq.noteMultiTransmission ("AA1BB K5PO -05");
  seq.processPeriod ({makeDecode ("K5PO AA1BB R-07", -6, 1100, 0)}, 0, 30030, "20m", "FT8");
  seq.noteMultiTransmission ("AA1BB K5PO RR73");

  // Partner misses first RR73 -> logs on RR73 sent.
  auto p2 = seq.processPeriod ({makeDecode ("K5PO AA1BB R-07", -6, 1100, 0)}, 0, 30060, "20m", "FT8");
  check (p2.completed.size () == 1, "item4b: logged on RR73 sent");
  seq.noteMultiTransmission ("AA1BB K5PO RR73");

  // Partner now sends 73 -> moves to Logged, MUST NOT double-log.
  auto p3 = seq.processPeriod ({makeDecode ("K5PO AA1BB 73", -6, 1100, 0)}, 0, 30090, "20m", "FT8");
  check (p3.completed.empty (), "item4b: 73 after RR73-log does not double-log");
  check (p3.qsoSlots[0].step == QsoStep::Logged && p3.qsoSlots[0].nextTxMessage.empty (), "item4b: slot reaches Logged cleanly");
}

static void testItem5_LogAndMoveOn ()
{
  MultiQsoSequencer seq (2);
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMode (SequencerMode::Hunt);

  // Grid step (pre-report): must NOT allow Log and Move On.
  seq.processPeriod ({makeDecode ("CQ W5STUCK EM13", -10, 1200, 0)}, 0, 40000, "40m", "FT8");
  check (!MultiQsoSequencer::canLogAndMoveOn (seq.qsoSlots ()[0]), "item5: disabled at Grid step");
  CompletedQso dummy;
  check (!seq.logAndMoveOn (0, 40010, "40m", "FT8", &dummy), "item5: logAndMoveOn rejects Grid step");

  // Advance to RReport (we received their -12, we send R-10).
  seq.noteMultiTransmission ("W5STUCK K5PO EM26");
  seq.processPeriod ({makeDecode ("K5PO W5STUCK -12", -10, 1200, 0)}, 0, 40030, "40m", "FT8");
  check (seq.qsoSlots ()[0].step == QsoStep::RReport, "item5: slot at RReport");
  check (!MultiQsoSequencer::canLogAndMoveOn (seq.qsoSlots ()[0]), "item5: disabled until R+report is transmitted");
  seq.noteMultiTransmission ("W5STUCK K5PO R-10");
  check (MultiQsoSequencer::canLogAndMoveOn (seq.qsoSlots ()[0]), "item5: enabled at RReport after R+report is sent");

  // Queue a Next station so we can verify backfill on Log and Move On.
  seq.manualAdd (makeDecode ("CQ W6NEXT CM87", -4, 1500, 0), 0, 40031, "40m", "FT8");
  seq.manualAdd (makeDecode ("CQ W7WAIT DN06", -6, 1700, 0), 0, 40032, "40m", "FT8");
  check (seq.hasNext (), "item5: W7WAIT queued in Next");

  CompletedQso logged;
  PeriodResult rel;
  check (seq.logAndMoveOn (0, 40045, "40m", "FT8", &logged, &rel), "item5: logAndMoveOn succeeds");
  check (logged.call == "W5STUCK" && logged.grid == "EM13" && logged.rptSent == "-10" && logged.rptRcvd == "-12" && logged.live,
         "item5: logged QSO carries captured grid & reports");
  check (rel.released.size () == 1 && rel.released[0].call == "W5STUCK", "item5: released populated for Recent");
  check (seq.sessionLastWorked ("W5STUCK", "40m", "FT8") == 40045, "item5: W5STUCK marked worked (no re-pick)");
  check (seq.qsoSlots ()[0].call == "W7WAIT", "item5: slot backfilled immediately from Next");

  // Verify W5STUCK is not re-picked when calling CQ again.
  auto pAfter = seq.processPeriod ({makeDecode ("CQ W5STUCK EM13", -10, 1200, 0)}, 0, 40060, "40m", "FT8");
  bool repicked = false;
  for (auto const& s : pAfter.qsoSlots) if (s.call == "W5STUCK") repicked = true;
  check (!repicked, "item5: W5STUCK is not re-picked after Log and Move On");
}

static void testItem6_GeometryStateValidators ()
{
  unsigned char const goodGeom[24] = {0x01, 0xd9, 0xd0, 0xcb, 0x00, 0x03, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
  unsigned char const badMagic[24] = {0x00, 0xd9, 0xd0, 0xcb, 0x00, 0x03};
  unsigned char const badVer[24]   = {0x01, 0xd9, 0xd0, 0xcb, 0x00, 0x99};
  check (isValidQtGeometry (goodGeom, sizeof (goodGeom)), "item6: valid Qt geometry accepted");
  check (!isValidQtGeometry (badMagic, sizeof (badMagic)), "item6: bad geometry magic rejected");
  check (!isValidQtGeometry (badVer, sizeof (badVer)), "item6: bad geometry version rejected");
  check (!isValidQtGeometry (goodGeom, 10), "item6: truncated geometry rejected");
  check (!isValidQtGeometry (nullptr, 24), "item6: null geometry rejected");

  unsigned char const goodState[20] = {0x00, 0x00, 0x00, 0xff, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
  check (isValidQtMainWindowState (goodState, sizeof (goodState)), "item6: valid MainWindow state accepted");
  check (!isValidQtMainWindowState (badMagic, sizeof (badMagic)), "item6: bad MainWindow state rejected");
  check (isValidQtSplitterState (goodState, 16), "item6: valid Splitter state accepted");
  check (!isValidQtSplitterState (goodState, 8), "item6: truncated Splitter state rejected");
}

static void testItem7_LatePassSnrSync_Kb3z ()
{
  MultiQsoSequencer seq (2);
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMode (SequencerMode::Run);

  // Early pass decodes KB3Z at -01 dB.
  auto pEarly = seq.processPeriod ({makeDecode ("K5PO KB3Z FM19", -1, 1300, 0)}, 0, 50000, "40m", "FT8");
  check (pEarly.qsoSlots[0].rptSent == "-01" && pEarly.qsoSlots[0].nextTxMessage == "KB3Z K5PO -01", "item7: early pass sets -01");

  // Late pass decodes KB3Z at 0 dB before we transmit -> report must update to +00.
  auto pLate = seq.processLateDecode ({makeDecode ("K5PO KB3Z FM19", 0, 1300, 0)}, 0, 50002, "40m", "FT8");
  check (pLate.qsoSlots[0].snr == 0 && pLate.qsoSlots[0].rptSent == "+00"
         && pLate.qsoSlots[0].nextTxMessage == "KB3Z K5PO +00", "item7: late pass updates report to +00");

  // Worse SNR on another late pass must NOT downgrade.
  auto pWorse = seq.processLateDecode ({makeDecode ("K5PO KB3Z FM19", -3, 1300, 0)}, 0, 50003, "40m", "FT8");
  check (pWorse.qsoSlots[0].rptSent == "+00", "item7: worse late-pass SNR does not downgrade");

  // Once transmitted, a later pass must NOT mutate rptSent.
  seq.noteMultiTransmission ("KB3Z K5PO +00");
  auto pAfterTx = seq.processLateDecode ({makeDecode ("K5PO KB3Z FM19", 5, 1300, 0)}, 0, 50004, "40m", "FT8");
  check (pAfterTx.qsoSlots[0].rptSent == "+00", "item7: rptSent frozen after TX");

  // A late decode of the same station that is not addressed to us must not rewrite the report.
  MultiQsoSequencer seq2 (2);
  seq2.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq2.setMode (SequencerMode::Run);
  seq2.processPeriod ({makeDecode ("K5PO KB3Z FM19", -1, 1300, 0)}, 0, 51000, "40m", "FT8");
  auto pOther = seq2.processLateDecode ({makeDecode ("W1AW KB3Z FM19", 6, 1300, 0)}, 0, 51002, "40m", "FT8");
  check (pOther.qsoSlots[0].rptSent == "-01", "item7: late decode not addressed to us does not change rptSent");
}

static void testReview_ImmediateRr73LogAndQsy ()
{
  MultiQsoSequencer seq (2);
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMode (SequencerMode::Run);

  seq.processPeriod ({makeDecode ("K5PO KN4VTX EM60", -9, 1000, 0)}, 0, 20000, "80m", "FT8");
  seq.noteMultiTransmission ("KN4VTX K5PO -09");
  seq.processPeriod ({makeDecode ("K5PO KN4VTX R-16", -12, 1000, 0)}, 0, 20030, "80m", "FT8");
  seq.noteMultiTransmission ("KN4VTX K5PO RR73");

  auto flushed = seq.flushCompletedRr73Sent (20045, "80m", "FT8");
  check (flushed.size () == 1 && flushed[0].call == "KN4VTX" && flushed[0].live, "review: RR73 TX logs immediately");
  check (seq.sessionLastWorked ("KN4VTX", "80m", "FT8") == 20045, "review: immediate log marks session worked");
  check (seq.flushCompletedRr73Sent (20046, "80m", "FT8").empty (), "review: second flush does not double-log");

  auto p2 = seq.processPeriod ({makeDecode ("K5PO KN4VTX R-16", -13, 1000, 0)}, 0, 20060, "80m", "FT8");
  check (p2.completed.empty (), "review: next period does not double-log after immediate flush");
  check (p2.qsoSlots[0].logged, "review: courtesy RR73 slot stays logged");

  MultiQsoSequencer seqQsy (2);
  seqQsy.setMyStation ("K5PO", "EM26", "NA", "United States");
  seqQsy.setMode (SequencerMode::Run);
  seqQsy.processPeriod ({makeDecode ("K5PO AA1BB FN42", -5, 1100, 0)}, 0, 30000, "20m", "FT8");
  seqQsy.noteMultiTransmission ("AA1BB K5PO -05");
  seqQsy.processPeriod ({makeDecode ("K5PO AA1BB R-07", -6, 1100, 0)}, 0, 30030, "20m", "FT8");
  seqQsy.noteMultiTransmission ("AA1BB K5PO RR73");
  auto qsyDone = seqQsy.clearActiveForQsy (30045, "20m", "FT8");
  check (qsyDone.size () == 1 && qsyDone[0].call == "AA1BB", "review: QSY logs RR73-sent QSO instead of dropping it");
  check (seqQsy.sessionLastWorked ("AA1BB", "20m", "FT8") == 30045, "review: QSY-logged station stays a session dupe");
  check (!seqQsy.hasActiveSlots (), "review: QSY still clears slots after logging completed QSO");
}

static void testReview_DropLoggedCourtesySlot ()
{
  MultiQsoSequencer seq (2);
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMode (SequencerMode::Run);
  seq.processPeriod ({makeDecode ("K5PO KN4VTX EM60", -9, 1000, 0)}, 0, 20000, "80m", "FT8");
  seq.noteMultiTransmission ("KN4VTX K5PO -09");
  seq.processPeriod ({makeDecode ("K5PO KN4VTX R-16", -12, 1000, 0)}, 0, 20030, "80m", "FT8");
  seq.noteMultiTransmission ("KN4VTX K5PO RR73");
  seq.flushCompletedRr73Sent (20045, "80m", "FT8");
  check (!seq.heldLoggedQsos ().empty (), "review: logged courtesy QSO is held for Recent");
  PeriodResult rel;
  check (seq.dropAndBackfill (0, 20050, &rel), "review: drop courtesy slot");
  check (rel.released.size () == 1 && rel.released[0].call == "KN4VTX", "review: drop releases held logged QSO to Recent");
  check (seq.heldLoggedQsos ().empty (), "review: heldLogged cleared after drop");
}

int main ()
{
  testItem3_QsyClearsSlots ();
  testItem4_StockLoggingAtRr73_Kn4vtx ();
  testItem4_NoDoubleLogWhen73Arrives ();
  testItem5_LogAndMoveOn ();
  testItem6_GeometryStateValidators ();
  testItem7_LatePassSnrSync_Kb3z ();
  testReview_ImmediateRr73LogAndQsy ();
  testReview_DropLoggedCourtesySlot ();
  std::printf ("alpha12 tests: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail == 0 ? 0 : 1;
}
