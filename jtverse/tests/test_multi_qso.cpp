// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// Offline unit test & timing benchmark for MultiQsoSequencer and LogQueue.

#include "jtverse/src/LogQueue.hpp"
#include "jtverse/src/MultiQsoSequencer.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace omnijt;

namespace {

int g_passed = 0;
int g_failed = 0;

void check (bool cond, std::string const& desc)
{
  if (cond)
    {
      ++g_passed;
      std::cout << "  [PASS] " << desc << "\n";
    }
  else
    {
      ++g_failed;
      std::cout << "  [FAIL] " << desc << "\n";
    }
}

DecodedInput makeDecode (std::string const& msg,
                         int snr,
                         int freqHz,
                         std::string const& country,
                         std::string const& continent,
                         double distanceKm,
                         bool neededDxcc = false,
                         bool neededDxccOnBand = false,
                         bool newCall = true,
                         bool dupeOnBandMode = false)
{
  DecodedInput d;
  parseFt8Message (msg, d);
  d.snr = snr;
  d.freqHz = freqHz;
  d.country = country;
  d.continent = continent;
  d.distanceKm = distanceKm;
  d.neededDxcc = neededDxcc;
  d.neededDxccOnBand = neededDxccOnBand;
  d.newCall = newCall;
  d.dupeOnBandMode = dupeOnBandMode;
  return d;
}

} // namespace

int main ()
{
  std::cout << "=== JTverse 0.1.0-alpha2 Multi-QSO Offline Test Suite ===\n\n";

  // (a) 3 callers in one period fill 3 slots, ordered by priority
  std::cout << "Test (a): 3 callers fill 3 slots ordered by priority\n";
  {
    MultiQsoSequencer seq (3);
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMode (SequencerMode::Run);

    std::vector<DecodedInput> p1 = {
      makeDecode ("K5PO W1AW FN31", -5, 1100, "United States", "NA", 1900.0, false, false, true),
      makeDecode ("K5PO JA1ABC PM95", -14, 1400, "Japan", "AS", 10400.0, false, true, true),
      makeDecode ("K5PO P5DX PM29", -18, 1700, "DPR of Korea", "AS", 11100.0, true, true, true),
      makeDecode ("K5PO K0DUP EM29", -2, 1900, "United States", "NA", 300.0, false, false, false, true), // dupe skipped
    };

    auto r1 = seq.processPeriod (p1, /*rxParity=*/0, 1735490000, "20m", "FT8");
    check (r1.qsoSlots.size () == 3, "3 slots returned");
    check (r1.qsoSlots[0].call == "P5DX", "slot 0 = P5DX (needed DXCC first)");
    check (r1.qsoSlots[1].call == "JA1ABC", "slot 1 = JA1ABC (needed DXCC on band second)");
    check (r1.qsoSlots[2].call == "W1AW", "slot 2 = W1AW (new call third; dupe K0DUP skipped)");
    check (r1.qsoSlots[0].nextTxMessage == "P5DX K5PO -18", "slot 0 TX = P5DX K5PO -18");
    check (r1.qsoSlots[1].nextTxMessage == "JA1ABC K5PO -14", "slot 1 TX = JA1ABC K5PO -14");
    check (r1.qsoSlots[2].nextTxMessage == "W1AW K5PO -05", "slot 2 TX = W1AW K5PO -05");
    check (r1.qsoSlots[0].txParity == 1, "TX parity is odd (opposite of even RX period)");
  }

  // (b) Slots progress through Report -> R-Report -> RR73 -> Logged over subsequent periods
  std::cout << "\nTest (b): Full progression through Report, R-Report, RR73, Logged\n";
  {
    MultiQsoSequencer seq (3);
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMode (SequencerMode::Run);

    // Period 1: 3 callers send Grid
    auto r1 = seq.processPeriod ({
      makeDecode ("K5PO DL1AAA JO52", -12, 1000, "Fed. Rep. of Germany", "EU", 7800.0, false, true, true),
      makeDecode ("K5PO VK2BBB QF56", -15, 1300, "Australia", "OC", 14200.0, false, false, true),
      makeDecode ("K5PO PY1CCC GG87", -10, 1600, "Brazil", "SA", 8100.0, false, false, true),
    }, 0, 1735490000, "20m", "FT8");
    check (r1.qsoSlots[0].step == QsoStep::Report && r1.qsoSlots[0].nextTxMessage == "DL1AAA K5PO -12",
           "P1 DL1AAA at Report -> DL1AAA K5PO -12");
    check (r1.qsoSlots[1].step == QsoStep::Report && r1.qsoSlots[1].nextTxMessage == "VK2BBB K5PO -15",
           "P1 VK2BBB at Report -> VK2BBB K5PO -15");
    check (r1.qsoSlots[2].step == QsoStep::Report && r1.qsoSlots[2].nextTxMessage == "PY1CCC K5PO -10",
           "P1 PY1CCC at Report -> PY1CCC K5PO -10");

    // Period 2: DL1AAA sends Report (-09 -> we send R-12), VK2BBB & PY1CCC send R-Report (we send RR73)
    auto r2 = seq.processPeriod ({
      makeDecode ("K5PO DL1AAA -09", -11, 1000, "Fed. Rep. of Germany", "EU", 7800.0),
      makeDecode ("K5PO VK2BBB R-14", -14, 1300, "Australia", "OC", 14200.0),
      makeDecode ("K5PO PY1CCC R-08", -9, 1600, "Brazil", "SA", 8100.0),
    }, 0, 1735490030, "20m", "FT8");
    check (r2.qsoSlots[0].step == QsoStep::RReport && r2.qsoSlots[0].nextTxMessage == "DL1AAA K5PO R-12",
           "P2 DL1AAA at R-Report -> DL1AAA K5PO R-12");
    check (r2.qsoSlots[1].step == QsoStep::RR73 && r2.qsoSlots[1].nextTxMessage == "VK2BBB K5PO RR73",
           "P2 VK2BBB at RR73 -> VK2BBB K5PO RR73");
    check (r2.qsoSlots[2].step == QsoStep::RR73 && r2.qsoSlots[2].nextTxMessage == "PY1CCC K5PO RR73",
           "P2 PY1CCC at RR73 -> PY1CCC K5PO RR73");

    // Period 3: DL1AAA sends RR73, VK2BBB & PY1CCC send 73 -> all 3 Logged!
    auto r3 = seq.processPeriod ({
      makeDecode ("K5PO DL1AAA RR73", -11, 1000, "Fed. Rep. of Germany", "EU", 7800.0),
      makeDecode ("K5PO VK2BBB 73", -14, 1300, "Australia", "OC", 14200.0),
      makeDecode ("K5PO PY1CCC 73", -9, 1600, "Brazil", "SA", 8100.0),
    }, 0, 1735490060, "20m", "FT8");
    check (r3.completed.size () == 3, "P3 all 3 QSOs completed simultaneously");
    check (r3.qsoSlots[0].step == QsoStep::Logged && r3.qsoSlots[0].nextTxMessage == "DL1AAA K5PO 73",
           "P3 DL1AAA Logged with final 73");
    check (r3.qsoSlots[1].step == QsoStep::Logged && r3.qsoSlots[2].step == QsoStep::Logged,
           "P3 VK2BBB and PY1CCC Logged");
  }

  // (c) Non-answering caller dropped after 3 tries and slot refills
  std::cout << "\nTest (c): Non-answering caller dropped after 3 tries and refilled\n";
  {
    MultiQsoSequencer seq (2);
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMode (SequencerMode::Run);

    // Try 1
    auto r1 = seq.processPeriod ({
      makeDecode ("K5PO G3AAA IO91", -10, 1000, "England", "EU", 6900.0),
      makeDecode ("K5PO F5BBB JN18", -12, 1300, "France", "EU", 7300.0),
    }, 0, 1735490100, "20m", "FT8");
    check (r1.qsoSlots[0].call == "F5BBB" && r1.qsoSlots[1].call == "G3AAA", "Both slots filled (furthest F5BBB first)");
    // alpha10 (G2): a try counts only after we actually transmitted to the slot.
    for (auto const& q : r1.qsoSlots) if (!q.nextTxMessage.empty ()) seq.noteMultiTransmission (q.nextTxMessage);

    // Try 2 (G3AAA silent, F5BBB advances)
    auto r2 = seq.processPeriod ({
      makeDecode ("K5PO F5BBB R-11", -12, 1300, "France", "EU", 7300.0),
    }, 0, 1735490130, "20m", "FT8");
    check (r2.qsoSlots[1].call == "G3AAA" && r2.qsoSlots[1].tries == 2, "G3AAA on try 2");
    for (auto const& q : r2.qsoSlots) if (!q.nextTxMessage.empty ()) seq.noteMultiTransmission (q.nextTxMessage);

    // Try 3 (G3AAA still silent)
    auto r3 = seq.processPeriod ({}, 0, 1735490160, "20m", "FT8");
    check (r3.qsoSlots[1].call == "G3AAA" && r3.qsoSlots[1].tries == 3, "G3AAA on try 3");
    for (auto const& q : r3.qsoSlots) if (!q.nextTxMessage.empty ()) seq.noteMultiTransmission (q.nextTxMessage);

    // Period 4: G3AAA silent after 3 tries -> dropped and refilled by I2CCC
    auto r4 = seq.processPeriod ({
      makeDecode ("K5PO I2CCC JN45", -8, 1500, "Italy", "EU", 8200.0),
    }, 0, 1735490190, "20m", "FT8");
    check (r4.droppedCalls.size () == 1 && r4.droppedCalls[0] == "G3AAA", "G3AAA dropped after 3 tries");
    check (r4.qsoSlots[1].call == "I2CCC" && r4.qsoSlots[1].step == QsoStep::Report, "Slot 1 refilled with I2CCC");
  }

  // (d) Needed DXCC arriving with all slots busy bumps least-advanced pre-report slot, never RR73
  std::cout << "\nTest (d): Needed DXCC bumps least-advanced pre-report slot, never RR73\n";
  {
    MultiQsoSequencer seq (2);
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMode (SequencerMode::Run);

    // Fill 2 slots
    seq.processPeriod ({
      makeDecode ("K5PO K1AAA FN42", -5, 1000, "United States", "NA", 2100.0),
      makeDecode ("K5PO K2BBB FN20", -6, 1200, "United States", "NA", 1700.0),
    }, 0, 1735490200, "20m", "FT8");

    // Advance K1AAA to RR73; leave K2BBB at Report (pre-report)
    auto r2 = seq.processPeriod ({
      makeDecode ("K5PO K1AAA R-04", -5, 1000, "United States", "NA", 2100.0),
      makeDecode ("K5PO 3Y0X JD15", -16, 1800, "Bouvet Island", "AF", 13500.0, /*neededDxcc=*/true, true, true),
    }, 0, 1735490230, "20m", "FT8");
    check (r2.qsoSlots[0].call == "K1AAA" && r2.qsoSlots[0].step == QsoStep::RR73, "Slot 0 (K1AAA at RR73) NOT bumped");
    // alpha11: K2BBB called us and got a report, so a needed DXCC no longer bumps it.
    check (r2.bumpedCalls.empty (), "Slot 1 (K2BBB at Report, answered with a report) not bumped");
    check (r2.qsoSlots[1].call == "K2BBB", "K2BBB kept in slot 1");

    // Now advance 3Y0X to RR73 too; another needed DXCC arrives -> must NOT bump either RR73 slot!
    auto r3 = seq.processPeriod ({
      makeDecode ("K5PO 3Y0X R-15", -16, 1800, "Bouvet Island", "AF", 13500.0, true, true, true),
      makeDecode ("K5PO FT5W ME53", -17, 2000, "Crozet Island", "AF", 16200.0, true, true, true),
    }, 0, 1735490260, "20m", "FT8");
    check (r3.bumpedCalls.empty (), "No RR73 slot bumped when all slots are at RR73");
    check (r3.qsoSlots[0].call == "K1AAA" && r3.qsoSlots[1].call == "K2BBB", "Slots preserved (K1AAA RR73, K2BBB Report)");
  }

  // (e) Directed "CQ EU" is not answered from NA in Hunt mode
  std::cout << "\nTest (e): Directed CQ filtering in Hunt mode (CQ EU skipped from NA)\n";
  {
    MultiQsoSequencer seq (3);
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMode (SequencerMode::Hunt);

    auto r1 = seq.processPeriod ({
      makeDecode ("CQ EU DL1EU JO52", -5, 1000, "Fed. Rep. of Germany", "EU", 7800.0, true, true, true),
      makeDecode ("CQ DX W9USA EN52", -3, 1200, "United States", "NA", 900.0, false, false, true), // NA calling CQ DX -> skipped from NA
      makeDecode ("CQ DX ZL2DX RE78", -12, 1400, "New Zealand", "OC", 12500.0, false, true, true), // OC calling CQ DX -> allowed from NA
      makeDecode ("CQ NA G4NA IO91", -10, 1600, "England", "EU", 6900.0, false, false, true), // CQ NA -> allowed from NA
      makeDecode ("CQ POTA K5POTA EM12", -8, 1800, "United States", "NA", 500.0, false, false, true), // CQ POTA -> allowed
    }, 0, 1735490300, "20m", "FT8");

    check (r1.qsoSlots[0].call == "ZL2DX", "Slot 0 = ZL2DX (CQ DX from OC allowed, needed on band)");
    check (r1.qsoSlots[1].call == "G4NA", "Slot 1 = G4NA (CQ NA allowed, further than K5POTA)");
    check (r1.qsoSlots[2].call == "K5POTA", "Slot 2 = K5POTA (CQ POTA allowed)");
    check (r1.qsoSlots[0].nextTxMessage == "ZL2DX K5PO EM26", "Hunt mode TX1 = ZL2DX K5PO EM26");
    bool answeredEu = false;
    for (auto const& s : r1.qsoSlots) if (s.call == "DL1EU" || s.call == "W9USA") answeredEu = true;
    check (!answeredEu, "CQ EU and NA-to-NA CQ DX were both excluded");
  }

  // (f) LogQueue spaces 3 simultaneous completions 2 s apart with dedupe
  std::cout << "\nTest (f): LogQueue 2 s FIFO spacing and dedupe guard\n";
  {
    LogQueue lq (2000);
    auto makeQ = [] (std::string call, std::string grid, std::string cty, std::string rs, std::string rr, double dist, int f) {
      CompletedQso q;
      q.call = call; q.grid = grid; q.country = cty; q.rptSent = rs; q.rptRcvd = rr;
      q.band = "20m"; q.mode = "FT8"; q.distanceKm = dist; q.freqHz = f;
      q.timeOnUtcSec = 1735490000; q.timeOffUtcSec = 1735490060;
      return q;
    };
    CompletedQso q1 = makeQ ("DL1AAA", "JO52", "Germany", "-12", "-09", 7800, 1000);
    CompletedQso q2 = makeQ ("VK2BBB", "QF56", "Australia", "-15", "-14", 14200, 1300);
    CompletedQso q3 = makeQ ("PY1CCC", "GG87", "Brazil", "-10", "-08", 8100, 1600);

    check (lq.enqueue (q1), "Enqueued q1 (DL1AAA)");
    check (lq.enqueue (q2), "Enqueued q2 (VK2BBB)");
    check (lq.enqueue (q3), "Enqueued q3 (PY1CCC)");
    check (!lq.enqueue (q1), "Duplicate q1 rejected by dedupe guard");
    check (lq.pending () == 3, "3 QSOs pending in FIFO");

    CompletedQso out;
    check (lq.pollReady (10000, out) && out.call == "DL1AAA", "t=10.0s releases DL1AAA");
    check (!lq.pollReady (11500, out), "t=11.5s (<2s) holds VK2BBB");
    check (lq.pollReady (12000, out) && out.call == "VK2BBB", "t=12.0s (+2.0s) releases VK2BBB");
    check (!lq.pollReady (13999, out), "t=13.999s holds PY1CCC");
    check (lq.pollReady (14000, out) && out.call == "PY1CCC", "t=14.0s (+2.0s) releases PY1CCC");
    check (lq.pending () == 0, "Queue empty after 3 releases");

    std::string adif = LogQueue::formatAdifRecord (q1, "K5PO", "EM26", 14.074);
    check (adif.find ("<call:6>DL1AAA") != std::string::npos && adif.find ("<eor>") != std::string::npos,
           "ADIF formatting preserves call and <eor>");
  }

  // Timing benchmark: scoring 150 decodes
  std::cout << "\nBenchmark: Scoring 150 decodes (averaged over 1000 iterations)\n";
  {
    MultiQsoSequencer seq (3);
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMode (SequencerMode::Run);

    std::vector<DecodedInput> batch;
    batch.reserve (150);
    for (int i = 0; i < 150; ++i)
      {
        std::string call = "W" + std::to_string (i % 10) + "TST" + std::to_string (i);
        batch.push_back (makeDecode ("K5PO " + call + " FN42",
                                     -24 + (i % 30),
                                     500 + (i * 15),
                                     (i % 17 == 0) ? "Rare DX" : "United States",
                                     (i % 3 == 0) ? "EU" : "NA",
                                     500.0 + (i * 95.0),
                                     (i % 40 == 0),
                                     (i % 15 == 0),
                                     (i % 2 == 0)));
      }

    volatile int64_t sink = 0;
    constexpr int kIters = 1000;
    auto t0 = std::chrono::steady_clock::now ();
    for (int iter = 0; iter < kIters; ++iter)
      {
        int64_t sum = 0;
        for (auto const& d : batch)
          {
            sum += seq.scoreCandidate (d);
          }
        sink = sum;
      }
    auto t1 = std::chrono::steady_clock::now ();
    double avgUs = std::chrono::duration<double, std::micro> (t1 - t0).count () / kIters;
    (void) sink;

    std::cout << "  Measured 150-decode scoring time: " << avgUs << " us (" << (avgUs / 1000.0) << " ms)\n";
    check (avgUs < 1000.0, "Scoring 150 decodes takes well under 1 ms");
  }

  std::cout << "\nSummary: " << g_passed << " passed, " << g_failed << " failed\n";
  return (g_failed == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}
