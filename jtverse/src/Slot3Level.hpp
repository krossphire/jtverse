// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// tweaks: "Open slot 3 only when needed" (opt-in, default off).
//
// When on and Max QSOs is 3, the per-stream level is the 2-stream value
// (targetPeak/2, -6.02 dB) while at most 2 selected QSOs are about to be sent.
// When a third selected QSO is in the waveform built for our TX period, all
// streams use the 3-stream value (targetPeak/3, -9.54 dB).
// Callers waiting in the queue count in neither direction.
// The divisor is decided only when one of OUR TX periods builds its waveform
// and is stored in that period's TX config, so late-swap and retune reuse it.
// Afterwards the 3-stream level is held for 2 of our own TX periods with
// fewer than 3 streams.

#ifndef OMNIJT_SLOT3_LEVEL_HPP_
#define OMNIJT_SLOT3_LEVEL_HPP_

#include "jtverse/src/MultiQsoSequencer.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace omnijt {

class Slot3LevelSchedule
{
public:
  static constexpr int kHoldPeriods = 2;
  static constexpr int kWeakReportDb = -18;

  static bool parseReport (std::string const& text, int& db)
  {
    std::size_t i = 0;
    if (i < text.size () && text[i] == 'R') ++i;
    std::size_t const start = i;
    if (i < text.size () && (text[i] == '+' || text[i] == '-')) ++i;
    if (i >= text.size ()) return false;
    for (; i < text.size (); ++i)
      if (text[i] < '0' || text[i] > '9') return false;
    db = std::atoi (text.c_str () + start);
    return true;
  }

  // Expected to finish after this transmission: we send our closing
  // RR73/RRR/73, or this is the last allowed try.
  static bool finishesThisTx (QsoSlot const& s, int maxTries)
  {
    return s.step == QsoStep::RR73 || s.step == QsoStep::Logged || s.tries >= maxTries;
  }

  // streams: streams actually selected for this TX period.
  // The legacy fourth argument is ignored: waiting stations no longer count.
  int decideAtPeriodStart (bool enabled, int maxQsos, int streams, bool = false)
  {
    m_reason.clear ();
    if (!enabled || maxQsos != 3)
      {
        reset ();
        m_divisor = maxQsos < 1 ? 1 : maxQsos;
        return m_divisor;
      }
    bool const was3 = m_at3;
    if (streams >= 3)
      {
        m_at3 = true;
        m_hold = kHoldPeriods;
      }
    else if (m_at3)
      {
        if (m_hold > 0)
          --m_hold;
        else
          m_at3 = false;
      }
    m_divisor = m_at3 ? 3 : 2;
    if (streams > m_divisor) m_divisor = streams;
    if (!was3 && m_divisor == 3)
      {
        m_reason = "opened";
      }
    else if (was3 && m_divisor == 2)
      {
        m_reason = "stepped-down";
      }
    return m_divisor;
  }

  // Build decision for the messages about to be sent. Removes at most one
  // newly selected station and returns its index; otherwise returns -1.
  int prepare (bool enabled, int maxQsos, std::vector<std::string>& messages,
               std::vector<QsoSlot> const& qsoSlots, int maxTries = 3, bool allowDefer = true)
  {
    m_deferredCall.clear ();
    m_detail.clear ();
    m_eventCall.clear ();
    m_eventSlot = -1;
    if (!enabled || maxQsos != 3)
      {
        decideAtPeriodStart (enabled, maxQsos, static_cast<int> (messages.size ()));
        return -1;
      }

    auto slotFor = [&] (std::string const& msg) -> QsoSlot const* {
      DecodedInput d;
      if (!parseFt8Message (msg, d) || d.kind == MessageKind::CQ) return nullptr;
      for (auto const& s : qsoSlots)
        if (!s.isEmpty () && normalizeCall (s.call) == normalizeCall (d.toCall)) return &s;
      return nullptr;
    };
    auto directedCount = [] (std::vector<std::string> const& msgs) {
      int n = 0;
      for (auto const& m : msgs)
        {
          if (m.empty () || m.rfind ("CQ ", 0) == 0 || m == "CQ") continue;
          ++n;
        }
      return n;
    };

    int removed = -1;
    bool deferredNow = false;
    std::string heldCall;
    int heldSlot = -1;

    if (directedCount (messages) >= 3 && !m_at3)
      {
        // The third QSO is the newest station selected in this waveform.
        int candidate = -1;
        for (std::size_t i = 0; i < messages.size (); ++i)
          {
            QsoSlot const* s = slotFor (messages[i]);
            if (!s || s->transmitted) continue;
            if (candidate < 0) { candidate = static_cast<int> (i); continue; }
            QsoSlot const* c = slotFor (messages[static_cast<std::size_t> (candidate)]);
            // Prefer holding an automatic pick over an operator's manual pick.
            if ((c->pinned && !s->pinned)
                || (c->pinned == s->pinned && s->generation >= c->generation))
              candidate = static_cast<int> (i);
          }
        if (candidate >= 0)
          {
            QsoSlot const* held = slotFor (messages[static_cast<std::size_t> (candidate)]);
            heldCall = held->call;
            heldSlot = held->index;
            QsoSlot const* weak = nullptr;
            bool allShort = true;
            for (auto const& s : qsoSlots)
              {
                if (s.isEmpty () || &s == held || !s.transmitted || s.paused) continue;
                if (s.step == QsoStep::Logged && s.nextTxMessage.empty ()) continue;
                int db = 0;
                if (!parseReport (s.rptRcvd, db) || db > kWeakReportDb) continue;
                bool const shortDelay = finishesThisTx (s, maxTries);
                if (!shortDelay) allShort = false;
                if (!weak) weak = &s;
                else
                  {
                    // Report the partner that prevents a short deferral, if any.
                    if (!shortDelay && finishesThisTx (*weak, maxTries)) weak = &s;
                  }
              }
            if (weak && allowDefer)
              {
                if (allShort && !m_deferredPrevious)
                  {
                    messages.erase (messages.begin () + candidate);
                    removed = candidate;
                    deferredNow = true;
                    m_deferredCall = held->call;
                    m_detail = "held " + held->call + " for one TX period; weak partner "
                             + weak->call + " reported " + weak->rptRcvd;
                  }
                else
                  {
                    m_detail = std::string (m_deferredPrevious
                                  ? "after one deferred TX period"
                                  : "without deferring: weak partner needs more than one TX period")
                             + "; " + weak->call + " reported " + weak->rptRcvd;
                  }
              }
            else if (m_deferredPrevious)
              m_detail = "after one deferred TX period";
          }
      }

    // Only actual selected QSOs trigger the change. Keep the peak bound if a
    // waveform somehow contains three physical streams including a CQ.
    int const streams = static_cast<int> (messages.size ());
    int const directed = directedCount (messages);
    int const n = (directed >= 3 || streams >= 3) ? streams : directed;
    decideAtPeriodStart (true, maxQsos, n);

    if (deferredNow)
      {
        m_reason = "deferred-weak-partner";
      }
    else if (m_reason == "opened")
      {
        std::string start = "third QSO selected; first transmission starts this TX period";
        m_detail = m_detail.empty () ? start : start + "; " + m_detail;
      }
    else if (m_reason == "stepped-down")
      {
        m_detail = "slot 3 empty for 2 of our TX periods; no third QSO selected";
      }
    else
      {
        m_detail.clear ();
      }
    if (!m_reason.empty () && m_reason != "stepped-down")
      {
        m_eventCall = heldCall;
        m_eventSlot = heldSlot;
      }
    m_deferredPrevious = deferredNow;
    return removed;
  }

  std::string const& reason () const { return m_reason; }
  std::string const& detail () const { return m_detail; }
  std::string const& eventCall () const { return m_eventCall; }
  int eventSlot () const { return m_eventSlot; }
  std::string const& deferredCall () const { return m_deferredCall; }
  int divisor () const { return m_divisor; }
  bool atThreeStreamLevel () const { return m_at3; }

  void reset ()
  {
    m_at3 = false; m_hold = 0; m_divisor = 0;
    m_deferredPrevious = false;
    m_deferredCall.clear ();
    m_reason.clear ();
    m_detail.clear ();
  }

private:
  bool m_at3 {false};
  int m_hold {0};
  int m_divisor {0};
  bool m_deferredPrevious {false};
  std::string m_deferredCall;
  std::string m_reason;
  std::string m_detail;
  std::string m_eventCall;
  int m_eventSlot {-1};
};

} // namespace omnijt

#endif
