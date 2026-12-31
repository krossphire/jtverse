// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// Report-weighted power compensation ("Balance power by signal reports").
// ON by default. When OFF, every stream keeps the even-split amplitude.
//
// The sum of stream amplitudes stays equal to the even split for this period.
// Each stream stays within +/-3 dB of that even amplitude. With 2 streams the
// reachable range is about +2.2 / -3 dB, because the other stream cannot go
// below -3 dB while the sum is held.
//
// A partner report is normalized by the per-stream level we sent in the TX
// that the report measured: report_norm = report - our_level_dB_that_period,
// relative to the even split. Only the newest normalized report per partner
// is used. Reports below -20 dB are clamped to -20. If the partners' normalized
// reports differ by less than 2 dB, the split stays even.
//
// Desired amplitude is proportional to 10^(-report_norm/20), so a partner who
// hears us weaker gets a larger share, capped. A stream with no report of us
// (new QSO or CQ) keeps weight 1, and the others renormalize around it.

#ifndef OMNIJT_REPORT_COMPENSATION_HPP_
#define OMNIJT_REPORT_COMPENSATION_HPP_

#include "omnijt/MultiQsoSequencer.hpp"
#include "omnijt/Slot3Level.hpp"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace omnijt {

struct CompensationStream
{
  std::string message;
  std::string call;     // destination call, or "CQ"
  int slot = -1;
  bool hasReport = false;
  double reportNorm = 0.0;
};

struct CompensationDecision
{
  std::vector<double> scale;     // amplitude relative to the even split
  std::vector<double> levelDb;   // 20*log10(scale)
  std::vector<double> reportNorm;
  std::vector<bool> hasReport;
  std::vector<std::string> calls;
  std::vector<int> slots;
  double scaleSum = 0.0;
  bool applied = false;
};

class ReportCompensation
{
public:
  static constexpr double kCapDb = 3.0;
  static constexpr double kDeadbandDb = 2.0;
  static constexpr double kReportFloorDb = -20.0;

  static double capHigh () { return std::pow (10.0, kCapDb / 20.0); }
  static double capLow () { return std::pow (10.0, -kCapDb / 20.0); }

  static std::string destOf (std::string const& message)
  {
    DecodedInput d;
    if (!parseFt8Message (message, d)) return "";
    if (d.kind == MessageKind::CQ || message.rfind ("CQ", 0) == 0) return "CQ";
    return normalizeCall (d.toCall);
  }

  static bool isReportKind (MessageKind k)
  {
    return k == MessageKind::Report || k == MessageKind::RReport;
  }

  void setEnabled (bool on) { m_enabled = on; }
  bool enabled () const { return m_enabled; }

  void clear ()
  {
    m_lastLevel.clear ();
    m_norm.clear ();
    m_haveCq = false;
    m_cqLevel = 0.0;
    m_period = PeriodStore {};
  }

  // A decode from a partner, addressed to us, carrying their report of us.
  void noteReport (std::string const& fromCall, std::string const& reportText)
  {
    std::string const call = normalizeCall (fromCall);
    if (call.empty () || call == "CQ") return;
    int db = 0;
    if (!Slot3LevelSchedule::parseReport (reportText, db)) return;
    double report = static_cast<double> (db);
    if (report < kReportFloorDb) report = kReportFloorDb;
    double level = 0.0;
    auto it = m_lastLevel.find (call);
    if (it != m_lastLevel.end ()) level = it->second;
    else if (m_haveCq) level = m_cqLevel;
    m_norm[call] = report - level;
  }

  void noteDecode (DecodedInput const& d, std::string const& myCall)
  {
    if (normalizeCall (d.toCall) != normalizeCall (myCall)) return;
    if (!isReportKind (d.kind) || d.report.empty ()) return;
    noteReport (d.fromCall, d.report);
  }

  bool newestNorm (std::string const& call, double& out) const
  {
    auto it = m_norm.find (normalizeCall (call));
    if (it == m_norm.end ()) return false;
    out = it->second;
    return true;
  }

  // Decide weights for the waveform built at the start of our TX period.
  CompensationDecision decide (bool enabled, std::vector<std::string> const& messages,
                               std::vector<int> const& slotIds)
  {
    CompensationDecision d;
    int const n = static_cast<int> (messages.size ());
    d.scale.assign (static_cast<std::size_t> (n), 1.0);
    d.levelDb.assign (static_cast<std::size_t> (n), 0.0);
    d.reportNorm.assign (static_cast<std::size_t> (n), 0.0);
    d.hasReport.assign (static_cast<std::size_t> (n), false);
    d.calls.resize (static_cast<std::size_t> (n));
    d.slots.assign (static_cast<std::size_t> (n), -1);
    d.scaleSum = static_cast<double> (n);

    std::vector<double> weight (static_cast<std::size_t> (n), 1.0);
    int reported = 0;
    double lo = 0.0, hi = 0.0;
    for (int i = 0; i < n; ++i)
      {
        std::string const call = destOf (messages[static_cast<std::size_t> (i)]);
        d.calls[static_cast<std::size_t> (i)] = call;
        if (i < static_cast<int> (slotIds.size ())) d.slots[static_cast<std::size_t> (i)] = slotIds[static_cast<std::size_t> (i)];
        double norm = 0.0;
        if (call != "CQ" && !call.empty () && newestNorm (call, norm))
          {
            d.hasReport[static_cast<std::size_t> (i)] = true;
            d.reportNorm[static_cast<std::size_t> (i)] = norm;
            if (reported == 0) { lo = hi = norm; }
            else { lo = std::min (lo, norm); hi = std::max (hi, norm); }
            ++reported;
          }
      }

    bool const active = enabled && n >= 2 && reported >= 2 && (hi - lo) >= kDeadbandDb;
    if (active)
      {
        for (int i = 0; i < n; ++i)
          {
            if (!d.hasReport[static_cast<std::size_t> (i)]) continue;
            // Strongest normalized report keeps weight 1; weaker reports get more.
            weight[static_cast<std::size_t> (i)] = std::pow (10.0, (hi - d.reportNorm[static_cast<std::size_t> (i)]) / 20.0);
          }
        d.scale = project (weight, static_cast<double> (n));
        d.applied = true;
      }

    double sum = 0.0;
    for (int i = 0; i < n; ++i)
      {
        d.levelDb[static_cast<std::size_t> (i)] = 20.0 * std::log10 (d.scale[static_cast<std::size_t> (i)]);
        sum += d.scale[static_cast<std::size_t> (i)];
      }
    d.scaleSum = sum;

    m_period.total = static_cast<double> (n);
    m_period.byCall.clear ();
    m_period.bySlot.clear ();
    for (int i = 0; i < n; ++i)
      {
        if (!d.calls[static_cast<std::size_t> (i)].empty () && d.calls[static_cast<std::size_t> (i)] != "CQ")
          m_period.byCall[d.calls[static_cast<std::size_t> (i)]] = d.scale[static_cast<std::size_t> (i)];
        if (d.slots[static_cast<std::size_t> (i)] >= 0)
          m_period.bySlot[d.slots[static_cast<std::size_t> (i)]] = d.scale[static_cast<std::size_t> (i)];
      }
    m_lastDecision = d;
    return d;
  }

  // Record the level actually sent, so the next report can be normalized.
  void noteTransmitted (std::vector<std::string> const& messages, std::vector<double> const& scales)
  {
    for (std::size_t i = 0; i < messages.size (); ++i)
      {
        double const scale = i < scales.size () ? scales[i] : 1.0;
        double const level = scale > 0.0 ? 20.0 * std::log10 (scale) : 0.0;
        std::string const call = destOf (messages[i]);
        if (call == "CQ")
          {
            m_haveCq = true;
            m_cqLevel = level;
          }
        else if (!call.empty ())
          {
            m_lastLevel[call] = level;
          }
      }
  }

  // Late swap: reuse this period's stored weights. A new stream takes the
  // slot's stored weight, or even. If the sum would exceed the period total,
  // scale every stream down by the same factor.
  std::vector<double> weightsForLateSwap (std::vector<std::string> const& messages,
                                          std::vector<int> const& slotIds) const
  {
    std::vector<double> scales (messages.size (), 1.0);
    double sum = 0.0;
    for (std::size_t i = 0; i < messages.size (); ++i)
      {
        std::string const call = destOf (messages[i]);
        auto c = m_period.byCall.find (call);
        if (call != "CQ" && c != m_period.byCall.end ())
          scales[i] = c->second;
        else if (i < slotIds.size () && m_period.bySlot.count (slotIds[i]))
          scales[i] = m_period.bySlot.find (slotIds[i])->second;
        else
          scales[i] = 1.0;
        sum += scales[i];
      }
    if (m_period.total > 0.0 && sum > m_period.total + 1e-9)
      {
        double const f = m_period.total / sum;
        for (double& s : scales) s *= f;
      }
    return scales;
  }

  CompensationDecision const& lastDecision () const { return m_lastDecision; }

  std::string logText (CompensationDecision const& d) const
  {
    std::string s = d.applied ? "balanced" : "even";
    for (std::size_t i = 0; i < d.scale.size (); ++i)
      {
        s += " | ";
        s += d.calls[i].empty () ? "?" : d.calls[i];
        s += " weight ";
        s += fmt (d.levelDb[i]);
        s += " dB";
        if (d.hasReport[i])
          {
            s += " norm ";
            s += fmt (d.reportNorm[i]);
          }
        else s += " norm none";
      }
    return s;
  }

  // Find a common multiplier so clamped weights sum to target.
  // Each result stays within [capLow, capHigh].
  static std::vector<double> project (std::vector<double> const& weight, double target)
  {
    int const n = static_cast<int> (weight.size ());
    std::vector<double> a (static_cast<std::size_t> (n), 1.0);
    if (n == 0) return a;
    double const lo = capLow ();
    double const hi = capHigh ();
    double low = 0.0;
    double high = 1.0;
    auto sumAt = [&] (double lambda) {
      double sum = 0.0;
      for (double w : weight)
        {
          double v = std::max (w, 1e-12) * lambda;
          if (v < lo) v = lo;
          if (v > hi) v = hi;
          sum += v;
        }
      return sum;
    };
    while (sumAt (high) < target && high < 1e6) high *= 2.0;
    for (int i = 0; i < 80; ++i)
      {
        double const mid = 0.5 * (low + high);
        if (sumAt (mid) < target) low = mid;
        else high = mid;
      }
    double const lambda = 0.5 * (low + high);
    double sum = 0.0;
    for (int i = 0; i < n; ++i)
      {
        double v = std::max (weight[static_cast<std::size_t> (i)], 1e-12) * lambda;
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        a[static_cast<std::size_t> (i)] = v;
        sum += v;
      }
    // Small residual from clamping: distribute within the cap.
    for (int pass = 0; pass < 4 && std::abs (sum - target) > 1e-10; ++pass)
      {
        double const err = target - sum;
        int freeN = 0;
        for (double v : a)
          if ((err > 0.0 && v < hi - 1e-12) || (err < 0.0 && v > lo + 1e-12)) ++freeN;
        if (freeN == 0) break;
        double const add = err / freeN;
        sum = 0.0;
        for (double& v : a)
          {
            if ((err > 0.0 && v < hi - 1e-12) || (err < 0.0 && v > lo + 1e-12))
              {
                v += add;
                if (v < lo) v = lo;
                if (v > hi) v = hi;
              }
            sum += v;
          }
      }
    return a;
  }

private:
  static std::string fmt (double v)
  {
    char buf[32];
    std::snprintf (buf, sizeof (buf), "%+.2f", v);
    return buf;
  }

  struct PeriodStore
  {
    double total = 0.0;
    std::map<std::string, double> byCall;
    std::map<int, double> bySlot;
  };

  bool m_enabled {true};
  std::map<std::string, double> m_lastLevel; // call -> level dB relative to even, last TX
  std::map<std::string, double> m_norm;      // call -> newest normalized report
  bool m_haveCq {false};
  double m_cqLevel {0.0};
  PeriodStore m_period;
  CompensationDecision m_lastDecision;
};

} // namespace omnijt

#endif
