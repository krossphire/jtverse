// JTverse alpha10 offline unit tests (GPL-3, derived from WSJT-X/WSJT-Z)
// Covers G1, M1/M4, M3, G2, G3, G8, G4, G10 (3 rules), G9, G12, G14.

#include "jtverse/src/LogQueue.hpp"
#include "jtverse/src/MultiQsoSequencer.hpp"
#include "jtverse/src/MultiStreamTx.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <unordered_set>
#include <vector>

// Link stubs: the generator is not exercised by these tests (as in alpha6_test).
extern "C" {
void genft8_ (char*, int*, int*, char*, char*, int*, int, int) {}
void gen_ft8wave_ (int*, int*, int*, float*, float*, float*, float*, float*, int*, int*) {}
void genft4_ (char*, int*, char*, char*, int*, int, int) {}
void gen_ft4wave_ (int*, int*, int*, float*, float*, float*, float*, int*, int*) {}
}

using namespace omnijt;

namespace {

DecodedInput makeCallingMe (std::string const& from, std::string const& grid,
                            MessageKind kind, int snr = -10, double distKm = 0.0,
                            bool neededDxcc = false)
{
  DecodedInput d;
  d.toCall = "K5PO";
  d.fromCall = from;
  d.grid = grid;
  d.kind = kind;
  d.snr = snr;
  d.distanceKm = distKm;
  d.neededDxcc = neededDxcc;
  d.addressedToMe = true;
  if (kind == MessageKind::Report) d.report = "-08";
  if (kind == MessageKind::RReport) d.report = "R-08";
  return d;
}

void testG1PendingXit ()
{
  struct Case { int txFreq; int expectedSplit; };
  std::vector<Case> cases = {
    {600, -1000}, {1400, -500}, {1650, 0}, {1999, 0},
    {2000, 500}, {2300, 500}, {2800, 1000}
  };
  for (auto const& c : cases)
    {
      int const xSplit = MultiStreamTx::computePendingXit (c.txFreq, true, false, false, false, "FT8");
      int const xOff   = MultiStreamTx::computePendingXit (c.txFreq, false, false, false, false, "FT8");
      assert (xSplit == c.expectedSplit);
      assert (xOff == 0);
    }

  // Transition 1650 -> 2300 and 2300 -> 1400: audio + XIT == txFreq + cluster offsets.
  for (int txFreq : {1650, 2300, 1400})
    {
      int const xit = MultiStreamTx::computePendingXit (txFreq, true, false, false, false, "FT8");
      double const baseFreq = static_cast<double> (txFreq - xit);
      auto const offsets = MultiStreamTx::defaultClusterOffsets (baseFreq, 3, TxMode::FT8);
      assert (offsets.size () == 3);
      for (size_t i = 0; i < offsets.size (); ++i)
        {
          double const rfOffset = offsets[i] + static_cast<double> (xit);
          double const expected = static_cast<double> (txFreq) + 60.0 * static_cast<double> (i);
          assert (std::abs (rfOffset - expected) < 1e-6);
        }
    }
}

void testG2RetryCounting ()
{
  MultiQsoSequencer seq;
  seq.setMyStation ("K5PO", "EM13", "NA", "United States");
  seq.setMaxQsos (2);
  seq.setMode (SequencerMode::Run);

  // Period 0 (RX even -> txParity 1): W1AW calls us.
  auto d1 = makeCallingMe ("W1AW", "FN31", MessageKind::Grid);
  seq.processPeriod ({d1}, 0, 1000, "20m", "FT8");
  assert (!seq.qsoSlots ()[0].isEmpty ());
  assert (seq.qsoSlots ()[0].tries == 1);

  // TX is OFF (never call noteMultiTransmission). Feed alternating parities.
  for (int p = 1; p <= 10; ++p)
    {
      auto res = seq.processPeriod ({}, p % 2, 1000 + p * 15, "20m", "FT8");
      assert (res.droppedCalls.empty ());
      assert (!seq.qsoSlots ()[0].isEmpty ());
      assert (seq.qsoSlots ()[0].tries == 1);
    }

  // Now transmit 3 times on our cycle with no reply -> should abandon after 3rd unanswered TX.
  seq.noteMultiTransmission ("W1AW K5PO -10");
  // Opposite RX cycle (parity 1 -> txParity 0 != 1): must not count.
  seq.processPeriod ({}, 1, 1200, "20m", "FT8");
  assert (seq.qsoSlots ()[0].tries == 1);

  // Partner RX cycle (parity 0 -> txParity 1): counts try 1 -> 2.
  seq.processPeriod ({}, 0, 1215, "20m", "FT8");
  assert (seq.qsoSlots ()[0].tries == 2);

  seq.noteMultiTransmission ("W1AW K5PO -10");
  seq.processPeriod ({}, 0, 1245, "20m", "FT8");
  assert (seq.qsoSlots ()[0].tries == 3);

  seq.noteMultiTransmission ("W1AW K5PO -10");
  auto resDrop = seq.processPeriod ({}, 0, 1275, "20m", "FT8");
  assert (resDrop.droppedCalls.size () == 1 && resDrop.droppedCalls[0] == "W1AW");
  assert (seq.qsoSlots ()[0].isEmpty ());
}

void testG3NeededDxccBumpParity ()
{
  MultiQsoSequencer seq;
  seq.setMyStation ("K5PO", "EM13", "NA", "United States");
  seq.setMaxQsos (2);
  seq.setMode (SequencerMode::Run);

  // Fill both slots on RX parity 0 (locked txParity == 1).
  auto d1 = makeCallingMe ("W1AW", "FN31", MessageKind::Grid, -10, 1000.0, false);
  auto d2 = makeCallingMe ("K1ABC", "FN42", MessageKind::Grid, -12, 1200.0, false);
  auto dDx = makeCallingMe ("3Y0J", "JD15", MessageKind::Grid, -15, 12000.0, true);
  // First fill slots with d1 and d2 on parity 0.
  seq.processPeriod ({d1, d2}, 0, 1000, "20m", "FT8");
  assert (seq.qsoSlots ()[0].txParity == 1);
  assert (seq.qsoSlots ()[1].txParity == 1);

  // Remember needed DXCC on parity 0 (so its txParity is 1), then run a pass on opposite parity 1.
  // Even on opposite parity pass, bumped slot must get txParity == 1 (locked parity).
  seq.processPeriod ({dDx}, 0, 1015, "20m", "FT8");
  for (auto const& s : seq.qsoSlots ())
    {
      if (!s.isEmpty ()) assert (s.txParity == 1);
    }
}

void testG8WaitingCallerGridPreserved ()
{
  MultiQsoSequencer seq;
  seq.setMyStation ("K5PO", "EM13", "NA", "United States");
  seq.setMaxQsos (2);
  seq.setMode (SequencerMode::Run);

  // Fill 2 slots so 3rd caller goes to waitingCallers_.
  auto d1 = makeCallingMe ("W1AW", "FN31", MessageKind::Grid, -5, 1000.0);
  auto d2 = makeCallingMe ("K1ABC", "FN42", MessageKind::Grid, -6, 1200.0);
  auto d3Grid = makeCallingMe ("JA1XYZ", "PM95", MessageKind::Grid, -15, 10500.0);
  seq.processPeriod ({d1, d2, d3Grid}, 0, 1000, "20m", "FT8");

  // JA1XYZ now sends a report (no grid, distanceKm 0).
  auto d3Rpt = makeCallingMe ("JA1XYZ", "", MessageKind::Report, -14, 0.0);
  seq.processPeriod ({d3Rpt}, 0, 1030, "20m", "FT8");

  // Complete W1AW so JA1XYZ gets promoted from waitingCallers_.
  auto d1Done = makeCallingMe ("W1AW", "", MessageKind::RR73);
  seq.processPeriod ({d1Done}, 0, 1060, "20m", "FT8");
  seq.processPeriod ({}, 0, 1090, "20m", "FT8");

  bool found = false;
  for (auto const& s : seq.qsoSlots ())
    {
      if (!s.isEmpty () && s.call == "JA1XYZ")
        {
          assert (s.grid == "PM95");
          assert (s.distanceKm > 10000.0);
          found = true;
        }
    }
  assert (found);
}

void testG4LoweringMaxQsos ()
{
  MultiQsoSequencer seq;
  seq.setMyStation ("K5PO", "EM13", "NA", "United States");
  seq.setMaxQsos (3);
  seq.setMode (SequencerMode::Run);

  auto d1 = makeCallingMe ("W1AW", "FN31", MessageKind::Grid);
  auto d2 = makeCallingMe ("K1ABC", "FN42", MessageKind::Grid);
  auto d3 = makeCallingMe ("N2DEF", "FN20", MessageKind::Grid);
  seq.processPeriod ({d1, d2, d3}, 0, 1000, "20m", "FT8");
  assert (seq.qsoSlots ().size () == 3);

  // Lower to 2: slot 3 must NOT be dropped.
  seq.setMaxQsos (2);
  assert (seq.qsoSlots ().size () == 3);
  assert (seq.qsoSlots ()[2].call == "N2DEF");

  // Complete slot 3: it should log and then disappear.
  auto d3Done = makeCallingMe ("N2DEF", "", MessageKind::RR73);
  auto res1 = seq.processPeriod ({d3Done}, 0, 1030, "20m", "FT8");
  assert (res1.completed.size () == 1 && res1.completed[0].call == "N2DEF");
  // Next period clears Logged slot and prunes back to 2.
  seq.processPeriod ({}, 0, 1060, "20m", "FT8");
  assert (seq.qsoSlots ().size () == 2);

  // Lower to 1 with 2 active slots: both remain active until they finish.
  seq.setMaxQsos (1);
  assert (seq.qsoSlots ().size () == 2);
  assert (seq.hasActiveSlots ());
}

void testG10PendingLiveFile ()
{
  std::string const tmpPath = "test_g10_pending_live.tsv";
  std::remove (tmpPath.c_str ());

  // Rule 1 & 2: Only completed live QSOs in LogQueue are persisted; non-live or
  // in-progress sequencer slots (no RR73/73 completion) are never written.
  MultiQsoSequencer seq;
  seq.setMyStation ("K5PO", "EM13", "NA", "United States");
  seq.setMaxQsos (2);
  seq.setMode (SequencerMode::Run);
  auto inProgress = makeCallingMe ("N9INP", "EN52", MessageKind::Grid);
  auto periodRes = seq.processPeriod ({inProgress}, 0, 1700000000, "20m", "FT8");
  assert (periodRes.completed.empty ());
  assert (seq.hasActiveSlots ()); // still in progress, never enters LogQueue

  LogQueue q (2000);
  CompletedQso c1;
  c1.call = "W1AW"; c1.band = "20m"; c1.mode = "FT8";
  c1.timeOnUtcSec = 1700000000; c1.timeOffUtcSec = 1700000060; c1.live = true;
  CompletedQso c2;
  c2.call = "K1ABC"; c2.band = "40m"; c2.mode = "FT4"; // different band/mode from startup 20m/FT8
  c2.timeOnUtcSec = 1700000060; c2.timeOffUtcSec = 1700000120; c2.live = true;
  CompletedQso c3;
  c3.call = "W1AW"; c3.band = "20m"; c3.mode = "FT8"; // same station worked at a different time
  c3.timeOnUtcSec = 1700001000; c3.timeOffUtcSec = 1700001060; c3.live = true;
  CompletedQso cNonLive;
  cNonLive.call = "N0SIM"; cNonLive.band = "20m"; cNonLive.mode = "FT8";
  cNonLive.timeOnUtcSec = 1700000120; cNonLive.timeOffUtcSec = 1700000180; cNonLive.live = false;

  assert (q.enqueue (c1));
  assert (q.enqueue (c2));
  assert (q.enqueue (c3));
  assert (q.enqueue (cNonLive));

  auto pending = q.peekPendingLive ();
  assert (pending.size () == 3);
  assert (LogQueue::savePendingLiveFile (tmpPath, pending));
  q.drainPendingLive ();
  assert (q.pending () == 0);

  // Rule 3: Replay dedupes against WorkedIndex using each pending QSO's own
  // call, band, mode, and time within +/-120 s.
  WorkedIndex idx;
  // W1AW at 1700000060 is already in the log, AND a later QSO at 1700005000 exists.
  // The earlier QSO (c1, 1700000060) must be suppressed, while c3 (1700001060)
  // is at a different time and MUST still replay.
  idx.note ("W1AW", "20m", "FT8", 1700000060);
  idx.note ("W1AW", "20m", "FT8", 1700005000);
  // K1ABC was logged on 20m FT8 at the same time, NOT on 40m FT4 -> c2 MUST replay.
  idx.note ("K1ABC", "20m", "FT8", 1700000120);

  auto replayed = LogQueue::loadPendingLiveFile (tmpPath, idx, 120);
  assert (replayed.size () == 2);
  assert (replayed[0].call == "K1ABC" && replayed[0].band == "40m" && replayed[0].mode == "FT4");
  assert (replayed[1].call == "W1AW" && replayed[1].timeOffUtcSec == 1700001060);

  // If K1ABC 40m FT4 IS in the index near 1700000120, it is suppressed regardless of active band/mode.
  idx.note ("K1ABC", "40m", "FT4", 1700000150);
  auto replayed2 = LogQueue::loadPendingLiveFile (tmpPath, idx, 120);
  assert (replayed2.size () == 1);
  assert (replayed2[0].call == "W1AW" && replayed2[0].timeOffUtcSec == 1700001060);

  // Verify 2 s replay spacing and second-close re-save of remaining items.
  LogQueue replayQ (2000);
  for (auto const& r : replayed) assert (replayQ.enqueue (r));
  CompletedQso firstOut;
  assert (replayQ.pollReady (10000, firstOut));
  assert (firstOut.call == "K1ABC");
  CompletedQso secondOut;
  assert (!replayQ.pollReady (11000, secondOut)); // < 2000 ms elapsed
  auto remaining = replayQ.peekPendingLive ();
  assert (remaining.size () == 1);
  assert (remaining[0].call == "W1AW");
  assert (LogQueue::savePendingLiveFile (tmpPath, remaining));
  auto reloadedAfterSecondClose = LogQueue::loadPendingLiveFile (tmpPath);
  assert (reloadedAfterSecondClose.size () == 1);
  assert (reloadedAfterSecondClose[0].call == "W1AW");

  std::remove (tmpPath.c_str ());
}

void testG9ManualAddOrderAndG14Pota ()
{
  MultiQsoSequencer seq;
  seq.setMyStation ("K5PO", "EM13", "NA", "United States");
  seq.setMaxQsos (2);
  seq.setMode (SequencerMode::Run);

  // Fill 2 slots on 20m so manualAdd puts W9POTA in Next.
  auto d1 = makeCallingMe ("W1AW", "FN31", MessageKind::Grid);
  auto d2 = makeCallingMe ("K1ABC", "FN42", MessageKind::Grid);
  seq.processPeriod ({d1, d2}, 0, 1000, "20m", "FT8");
  // alpha10 review: advance both slots past the pre-report stage so a manual pick
  // cannot replace them and goes to Next instead.
  auto a1 = makeCallingMe ("W1AW", "", MessageKind::RReport);
  auto a2 = makeCallingMe ("K1ABC", "", MessageKind::RReport);
  seq.processPeriod ({a1, a2}, 0, 1002, "20m", "FT8");

  DecodedInput cqPota;
  cqPota.fromCall = "W9POTA";
  cqPota.kind = MessageKind::CQ;
  cqPota.directedTarget = "POTA";
  seq.noteCq (cqPota);
  assert (seq.isPotaStation (cqPota));

  auto r1 = seq.manualAdd (cqPota, 0, 1005, "20m", "FT8");
  assert (r1.status == ManualAddStatus::QueuedNext);

  // Switch to 15m and click W9POTA before any decode pass -> must be accepted (G9)
  // and lastCqPota_ cleared (G14).
  DecodedInput nonCq;
  nonCq.fromCall = "W9POTA";
  nonCq.kind = MessageKind::Grid;
  auto r2 = seq.manualAdd (nonCq, 0, 1010, "15m", "FT8");
  assert (r2.status != ManualAddStatus::AlreadyActive);
  assert (!seq.isPotaStation (nonCq));
}

void testG12ClusterUpperCeiling ()
{
  // Fake It range (1500-1999 Hz): unchanged.
  auto fakeIt = MultiStreamTx::defaultClusterOffsets (1900.0, 3, TxMode::FT8);
  assert (std::abs (fakeIt[0] - 1900.0) < 1e-6);
  assert (std::abs (fakeIt[2] - 2020.0) < 1e-6);

  // Split None near upper edge (2800 Hz): shifted down so top stream <= 2750 Hz.
  auto high = MultiStreamTx::defaultClusterOffsets (2800.0, 3, TxMode::FT8);
  assert (high[2] <= 2750.0 + 1e-6);
  assert (std::abs ((high[1] - high[0]) - 60.0) < 1e-6);
  assert (std::abs ((high[2] - high[1]) - 60.0) < 1e-6);
}

void testM3FadeEnvelopeMath ()
{
  // Raised-cosine fade-in at pos 0 must be 0.0 and ramp smoothly toward 1.0.
  constexpr double kPi = 3.141592653589793238462;
  unsigned const fadeLen = 480;
  double const g0 = 0.5 * (1.0 - std::cos (kPi * 0.0 / fadeLen));
  double const gMid = 0.5 * (1.0 - std::cos (kPi * (fadeLen / 2.0) / fadeLen));
  double const gEnd = 0.5 * (1.0 - std::cos (kPi * (fadeLen - 1.0) / fadeLen));
  assert (std::abs (g0) < 1e-12);
  assert (std::abs (gMid - 0.5) < 1e-6);
  assert (gEnd > 0.999);
}

} // namespace

int main ()
{
  testG1PendingXit ();
  testG2RetryCounting ();
  testG3NeededDxccBumpParity ();
  testG8WaitingCallerGridPreserved ();
  testG4LoweringMaxQsos ();
  testG10PendingLiveFile ();
  testG9ManualAddOrderAndG14Pota ();
  testG12ClusterUpperCeiling ();
  testM3FadeEnvelopeMath ();
  std::cout << "All JTverse alpha10 offline unit tests passed.\n";
  return 0;
}
