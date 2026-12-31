// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// Report-weighted power compensation ("Balance power by signal reports").
// ON by default. When OFF, every stream keeps the even-split amplitude.
//
// The sum of stream amplitudes stays equal to the even split for this period.
// Standard cap is +/-1.5 dB on every stream. If a weak partner repeats their
// previous message after one of our transmissions (an additional failed TX
// pass), that QSO escalates to +/-3.0 dB until the QSO advances.
//
// Edge-case guard for escalation: amplitude is only taken from streams whose
// partner's normalized report, after the cut, would stay at or above -17 dB
// (3 dB above the -20 dB decode floor). A partner already at -17 dB or worse is
// never reduced. If no stream has spare margin, escalation is blocked and the
// period stays at +/-1.5 dB. With 3 streams, reduction is taken only from
// streams with margin while still enforcing the cap on every stream.
//
// A partner report is normalized by the per-stream level we sent in the TX
// that the report measured: report_norm = report - our_level_dB_that_period,
// relative to the even split. Only the newest normalized report per partner
// is used. Reports below -20 dB are clamped to -20. If the partners' normalized
// reports differ by less than 2 dB, the split stays even.

#ifndef OMNIJT_REPORT_COMPENSATION_HPP_
#define OMNIJT_REPORT_COMPENSATION_HPP_

#include "jtverse/src/MultiQsoSequencer.hpp"
#include "jtverse/src/Slot3Level.hpp"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace omnijt {

struct CompensationEvent
{
  std::string call;
  std::string reason; // "escalate" or "de-escalate"
  std::string detail;
};

struct CompensationDecision
{
  std::vector<double> scale;     // amplitude relative to the even split
  std::vector<double> levelDb;   // 20*log10(scale)
  std::vector<double> reportNorm;
  std::vector<bool> hasReport;
  std::vector<bool> escalatedStream;
  std::vector<std::string> calls;
  std::vector<int> slotIds;
  double scaleSum = 0.0;
  double capDb = 1.5;
  bool applied = false;
  bool escalated = false;
  bool guardBlocked = false;
};

class ReportCompensation
{
public:
  static constexpr double kStandardCapDb = 1.5;
  static constexpr double kEscalatedCapDb = 3.0;
  static constexpr double kCapDb = kEscalatedCapDb;
  static constexpr double kDeadbandDb = 2.0;
  static constexpr double kReportFloorDb = -20.0;
  static constexpr double kGuardFloorDb = -17.0;

  static double standardCapHigh () { return std::pow (10.0, kStandardCapDb / 20.0); }
  static double standardCapLow () { return std::pow (10.0, -kStandardCapDb / 20.0); }
  static double escalatedCapHigh () { return std::pow (10.0, kEscalatedCapDb / 20.0); }
  static double escalatedCapLow () { return std::pow (10.0, -kEscalatedCapDb / 20.0); }
  static double capHigh () { return escalatedCapHigh (); }
  static double capLow () { return escalatedCapLow (); }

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
    m_prevLevel.clear ();
    m_prevHaveCq = false;
    m_lateBaseline = false;
    m_norm.clear ();
    m_partner.clear ();
    m_events.clear ();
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
    // M1: a late decode pass can arrive after the next TX has started and
    // recorded its new levels. The partner's report refers to the TX before
    // that, so normalize against the levels of the previous TX period.
    auto const& levels = m_lateBaseline ? m_prevLevel : m_lastLevel;
    auto it = levels.find (call);
    if (it != levels.end ()) level = it->second;
    else if (m_lateBaseline ? m_prevHaveCq : m_haveCq) level = m_lateBaseline ? m_prevCqLevel : m_cqLevel;
    m_norm[call] = report - level;
  }

  // Track partner message repeats (failed TX pass -> escalate) and QSO
  // advances (different message kind -> de-escalate).
  void notePartnerMessage (std::string const& fromCall, MessageKind kind)
  {
    std::string const call = normalizeCall (fromCall);
    if (call.empty () || call == "CQ" || kind == MessageKind::CQ || kind == MessageKind::Unknown)
      return;
    auto& st = m_partner[call];
    if (st.haveRx && st.txSinceLastRx)
      {
        if (kind == st.lastRxKind)
          {
            if (!st.escalated)
              {
                st.escalated = true;
                m_events.push_back ({call, "escalate",
                  call + " repeated message after our TX; +/-3.0 dB cap enabled"});
              }
          }
        else
          {
            if (st.escalated)
              {
                st.escalated = false;
                m_events.push_back ({call, "de-escalate",
                  call + " QSO advanced; back to +/-1.5 dB cap"});
              }
          }
      }
    st.haveRx = true;
    st.lastRxKind = kind;
    st.txSinceLastRx = false;
  }

  // M1: call before noteTransmitted() at the start of each TX period.
  void beginTxPeriod ()
  {
    m_prevLevel = m_lastLevel;
    m_prevHaveCq = m_haveCq;
    m_prevCqLevel = m_cqLevel;
  }

  void setLateBaseline (bool on) { m_lateBaseline = on; }

  void noteDecode (DecodedInput const& d, std::string const& myCall)
  {
    if (normalizeCall (d.toCall) != normalizeCall (myCall)) return;
    if (d.fromCall.empty () || d.kind == MessageKind::CQ || d.kind == MessageKind::Unknown)
      return;
    if (isReportKind (d.kind) && !d.report.empty ())
      noteReport (d.fromCall, d.report);
    notePartnerMessage (d.fromCall, d.kind);
  }

  bool isEscalated (std::string const& call) const
  {
    auto it = m_partner.find (normalizeCall (call));
    return it != m_partner.end () && it->second.escalated;
  }

  std::vector<CompensationEvent> takeEvents ()
  {
    std::vector<CompensationEvent> out;
    out.swap (m_events);
    return out;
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
    d.escalatedStream.assign (static_cast<std::size_t> (n), false);
    d.calls.resize (static_cast<std::size_t> (n));
    d.slotIds.assign (static_cast<std::size_t> (n), -1);
    d.scaleSum = static_cast<double> (n);
    d.capDb = kStandardCapDb;

    std::vector<double> weight (static_cast<std::size_t> (n), 1.0);
    int reported = 0;
    double lo = 0.0, hi = 0.0;
    for (int i = 0; i < n; ++i)
      {
        std::size_t const idx = static_cast<std::size_t> (i);
        std::string const call = destOf (messages[idx]);
        d.calls[idx] = call;
        if (i < static_cast<int> (slotIds.size ())) d.slotIds[idx] = slotIds[idx];
        double norm = 0.0;
        if (call != "CQ" && !call.empty ())
          {
            d.escalatedStream[idx] = isEscalated (call);
            if (newestNorm (call, norm))
              {
                d.hasReport[idx] = true;
                d.reportNorm[idx] = norm;
                if (reported == 0) { lo = hi = norm; }
                else { lo = std::min (lo, norm); hi = std::max (hi, norm); }
                ++reported;
              }
          }
      }

    bool const active = enabled && n >= 2 && reported >= 2 && (hi - lo) >= kDeadbandDb;
    if (active)
      {
        for (int i = 0; i < n; ++i)
          {
            std::size_t const idx = static_cast<std::size_t> (i);
            if (!d.hasReport[idx]) continue;
            // Strongest normalized report keeps weight 1; weaker reports get more.
            weight[idx] = std::pow (10.0, (hi - d.reportNorm[idx]) / 20.0);
          }

        double const loStdVal = standardCapLow ();
        double const hiStdVal = standardCapHigh ();
        std::vector<double> loStd (static_cast<std::size_t> (n), loStdVal);
        std::vector<double> hiStd (static_cast<std::size_t> (n), hiStdVal);
        auto stdScale = projectBounds (weight, static_cast<double> (n), loStd, hiStd);
        d.scale = stdScale;
        d.capDb = kStandardCapDb;
        d.applied = true;

        bool wantsEscalation = false;
        for (int i = 0; i < n; ++i)
          {
            std::size_t const idx = static_cast<std::size_t> (i);
            if (d.escalatedStream[idx] && d.hasReport[idx] && d.reportNorm[idx] < hi - 1e-6)
              {
                wantsEscalation = true;
                break;
              }
          }

        if (wantsEscalation)
          {
            double const hiEscVal = escalatedCapHigh ();
            std::vector<double> loEsc (static_cast<std::size_t> (n), 1.0);
            std::vector<double> hiEsc (static_cast<std::size_t> (n), hiStdVal);
            bool hasDonorMargin = false;
            double loSum = 0.0;

            for (int i = 0; i < n; ++i)
              {
                std::size_t const idx = static_cast<std::size_t> (i);
                if (d.escalatedStream[idx] && d.hasReport[idx])
                  hiEsc[idx] = hiEscVal;

                if (d.hasReport[idx])
                  {
                    if (d.reportNorm[idx] > kGuardFloorDb)
                      {
                        // Keep partner normalized report >= -17 dB after cut,
                        // and never exceed the +/-3.0 dB cap.
                        double const minCutDb = std::max (-kEscalatedCapDb, kGuardFloorDb - d.reportNorm[idx]);
                        double const guardLo = std::pow (10.0, minCutDb / 20.0);
                        loEsc[idx] = guardLo;
                        if (guardLo < stdScale[idx] - 1e-6)
                          hasDonorMargin = true;
                      }
                    else
                      {
                        // Never reduce a partner already at -17 dB or worse.
                        loEsc[idx] = 1.0;
                      }
                  }
                else
                  {
                    // Unreported stream has no confirmed spare margin.
                    loEsc[idx] = std::min (1.0, stdScale[idx]);
                  }
                if (loEsc[idx] > hiEsc[idx]) loEsc[idx] = hiEsc[idx];
                loSum += loEsc[idx];
              }

            if (hasDonorMargin && loSum <= static_cast<double> (n) + 1e-9)
              {
                auto escScale = projectBounds (weight, static_cast<double> (n), loEsc, hiEsc);
                bool improved = false;
                for (int i = 0; i < n; ++i)
                  {
                    std::size_t const idx = static_cast<std::size_t> (i);
                    if (d.escalatedStream[idx] && escScale[idx] > stdScale[idx] + 1e-4)
                      {
                        improved = true;
                        break;
                      }
                  }
                if (improved)
                  {
                    d.scale = std::move (escScale);
                    d.capDb = kEscalatedCapDb;
                    d.escalated = true;
                  }
                else
                  {
                    d.guardBlocked = true;
                  }
              }
            else
              {
                d.guardBlocked = true;
              }
          }
      }

    double sum = 0.0;
    for (int i = 0; i < n; ++i)
      {
        std::size_t const idx = static_cast<std::size_t> (i);
        d.levelDb[idx] = 20.0 * std::log10 (d.scale[idx]);
        sum += d.scale[idx];
      }
    d.scaleSum = sum;

    m_period.total = static_cast<double> (n);
    m_period.byCall.clear ();
    m_period.bySlot.clear ();
    for (int i = 0; i < n; ++i)
      {
        std::size_t const idx = static_cast<std::size_t> (i);
        if (!d.calls[idx].empty () && d.calls[idx] != "CQ")
          m_period.byCall[d.calls[idx]] = d.scale[idx];
        if (d.slotIds[idx] >= 0)
          m_period.bySlot[d.slotIds[idx]] = d.scale[idx];
      }
    m_lastDecision = d;
    return d;
  }

  // Record the level actually sent, so the next report can be normalized,
  // and mark directed partners so a repeat on the next RX triggers escalation.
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
            m_partner[call].txSinceLastRx = true;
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
    // M1: the amplitude budget follows the stream count actually sent after
    // the swap (the period total was the count at period start). Adding a
    // stream must not push existing streams below the cap, and dropping one
    // must not leave the sum above the new count.
    double const target = static_cast<double> (messages.size ());
    if (target > 0.0 && sum > 0.0 && std::fabs (sum - target) > 1e-9)
      {
        double const f = target / sum;
        for (double& s : scales) s *= f;
      }
    // Keep every stream inside the cap that applied to this period.
    double const cap = m_lastDecision.escalated ? kEscalatedCapDb : kStandardCapDb;
    double const hi = std::pow (10.0, cap / 20.0);
    double const lo = std::pow (10.0, -cap / 20.0);
    for (double& s : scales) s = std::min (hi, std::max (lo, s));
    return scales;
  }

  // M1: the scales MultiStreamTx::generate() actually applies: a sum above the
  // stream count is scaled back to it.
  static std::vector<double> appliedScales (std::vector<double> scales, std::size_t streams)
  {
    double sum = 0.0;
    for (double s : scales) sum += (s > 0.0 && std::isfinite (s)) ? s : 1.0;
    double const n = static_cast<double> (streams);
    if (sum > n && sum > 0.0)
      {
        for (double& s : scales) s = ((s > 0.0 && std::isfinite (s)) ? s : 1.0) * n / sum;
      }
    return scales;
  }

  CompensationDecision const& lastDecision () const { return m_lastDecision; }

  std::string decisionReason (CompensationDecision const& d) const
  {
    if (!d.applied) return "even";
    if (d.escalated) return "escalated-3db";
    if (d.guardBlocked) return "guard-blocked-1.5db";
    return "balanced-1.5db";
  }

  std::string logText (CompensationDecision const& d) const
  {
    std::string s = decisionReason (d);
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
        if (i < d.escalatedStream.size () && d.escalatedStream[i])
          s += " [esc]";
      }
    return s;
  }

  // Find a common multiplier so per-stream clamped weights sum to target.
  static std::vector<double> projectBounds (std::vector<double> const& weight, double target,
                                            std::vector<double> const& loVec,
                                            std::vector<double> const& hiVec)
  {
    int const n = static_cast<int> (weight.size ());
    std::vector<double> a (static_cast<std::size_t> (n), 1.0);
    if (n == 0) return a;
    double low = 0.0;
    double high = 1.0;
    auto sumAt = [&] (double lambda) {
      double sum = 0.0;
      for (int i = 0; i < n; ++i)
        {
          std::size_t const idx = static_cast<std::size_t> (i);
          double v = std::max (weight[idx], 1e-12) * lambda;
          if (v < loVec[idx]) v = loVec[idx];
          if (v > hiVec[idx]) v = hiVec[idx];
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
        std::size_t const idx = static_cast<std::size_t> (i);
        double v = std::max (weight[idx], 1e-12) * lambda;
        if (v < loVec[idx]) v = loVec[idx];
        if (v > hiVec[idx]) v = hiVec[idx];
        a[idx] = v;
        sum += v;
      }
    // Small residual from clamping: distribute within per-stream bounds.
    for (int pass = 0; pass < 4 && std::abs (sum - target) > 1e-10; ++pass)
      {
        double const err = target - sum;
        int freeN = 0;
        for (int i = 0; i < n; ++i)
          {
            std::size_t const idx = static_cast<std::size_t> (i);
            if ((err > 0.0 && a[idx] < hiVec[idx] - 1e-12)
                || (err < 0.0 && a[idx] > loVec[idx] + 1e-12))
              ++freeN;
          }
        if (freeN == 0) break;
        double const add = err / freeN;
        sum = 0.0;
        for (int i = 0; i < n; ++i)
          {
            std::size_t const idx = static_cast<std::size_t> (i);
            if ((err > 0.0 && a[idx] < hiVec[idx] - 1e-12)
                || (err < 0.0 && a[idx] > loVec[idx] + 1e-12))
              {
                a[idx] += add;
                if (a[idx] < loVec[idx]) a[idx] = loVec[idx];
                if (a[idx] > hiVec[idx]) a[idx] = hiVec[idx];
              }
            sum += a[idx];
          }
      }
    return a;
  }

  static std::vector<double> project (std::vector<double> const& weight, double target)
  {
    std::vector<double> lo (weight.size (), capLow ());
    std::vector<double> hi (weight.size (), capHigh ());
    return projectBounds (weight, target, lo, hi);
  }

private:
  static std::string fmt (double v)
  {
    char buf[32];
    std::snprintf (buf, sizeof (buf), "%+.2f", v);
    return buf;
  }

  struct PartnerState
  {
    bool haveRx = false;
    MessageKind lastRxKind = MessageKind::Unknown;
    bool txSinceLastRx = false;
    bool escalated = false;
  };

  struct PeriodStore
  {
    double total = 0.0;
    std::map<std::string, double> byCall;
    std::map<int, double> bySlot;
  };

  bool m_enabled {true};
  bool m_haveCq {false};
  double m_cqLevel {0.0};
  std::map<std::string, double> m_lastLevel;
  std::map<std::string, double> m_prevLevel;   // M1: levels sent in the TX period before the current one
  bool m_prevHaveCq {false};
  double m_prevCqLevel {0.0};
  bool m_lateBaseline {false};
  std::map<std::string, double> m_norm;
  std::map<std::string, PartnerState> m_partner;
  std::vector<CompensationEvent> m_events;
  PeriodStore m_period;
  CompensationDecision m_lastDecision;
};

} // namespace omnijt

#endif
