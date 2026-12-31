// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// strip-v2: pure (Qt-free) description of what each multi-QSO slot card shows.
// The step boxes carry the exchange data; the strip widget only paints this.
#ifndef OMNIJT_STRIP_CARD_MODEL_HPP_
#define OMNIJT_STRIP_CARD_MODEL_HPP_

#include "jtverse/src/MultiQsoSequencer.hpp"

#include <cstdio>
#include <string>

namespace omnijt {

enum class BoxState {
  Pending,   // not reached yet
  Done,      // exchange step completed
  Current,   // our next transmission for this QSO (outlined, accented)
  Waiting,   // we transmitted, awaiting the partner's reply
  Failed,    // last try used up, still no reply
};

struct StepBoxView {
  std::string label;   // small caption: Grid / Rpt / R-Rpt / RR73 / Log
  std::string value;   // larger value, empty when nothing known yet
  std::string badge;   // try counter on the current box, e.g. "1/3"
  BoxState state = BoxState::Pending;
};

struct SlotCardView {
  bool empty = true;
  StepBoxView boxes[5];
  std::string txLine;  // the one text line under the boxes
};

inline std::string stripMinus (std::string s)
{
  // ASCII '-' -> U+2212 MINUS SIGN, for a cleaner report readout.
  std::string out;
  for (char c : s)
    {
      if (c == '-') out += "\xE2\x88\x92";
      else out += c;
    }
  return out;
}

inline std::string stripHhMm (int64_t utcSec)
{
  if (utcSec <= 0) return {};
  int64_t sod = utcSec % 86400;
  if (sod < 0) sod += 86400;
  char buf[8];
  std::snprintf (buf, sizeof buf, "%02d%02d", static_cast<int> (sod / 3600),
                 static_cast<int> ((sod % 3600) / 60));
  return buf;
}

inline std::string stripLastWord (std::string const& m)
{
  auto const p = m.find_last_of (' ');
  return p == std::string::npos ? m : m.substr (p + 1);
}

inline bool stripIsEndToken (std::string const& w)
{
  return w == "RR73" || w == "RRR" || w == "73";
}

// maxTries: the sequencer's try limit (shown in the badge).
inline SlotCardView slotCardView (QsoSlot const& s, std::string const& cqMessage, int index,
                                  int maxTries = 3)
{
  SlotCardView v;
  char const * names[5] = {"Grid", "Rpt", "R-Rpt", "RR73", "Log"};
  for (int k = 0; k < 5; ++k) v.boxes[k].label = names[k];

  if (s.isEmpty ())
    {
      v.empty = true;
      if (index == 0 && !cqMessage.empty ()) v.txLine = "TX: " + cqMessage;
      return v;
    }
  v.empty = false;

  bool const logged = s.step == QsoStep::Logged || s.logged;
  int const step = static_cast<int> (s.step);          // 1..5
  int const cur = logged ? -1 : step - 1;              // current box index

  for (int k = 0; k < 5; ++k)
    {
      if (logged || k < cur) v.boxes[k].state = BoxState::Done;
      else if (k == cur)
        {
          if (s.tries >= maxTries) v.boxes[k].state = BoxState::Failed;
          else if (s.txPendingReply) v.boxes[k].state = BoxState::Waiting;
          else v.boxes[k].state = BoxState::Current;
        }
      else v.boxes[k].state = BoxState::Pending;
    }

  // Grid: their grid, or a dash once we are past the grid exchange without one.
  if (!s.grid.empty ()) v.boxes[0].value = s.grid;
  else if (logged || step >= static_cast<int> (QsoStep::Report)) v.boxes[0].value = "\xE2\x80\x94";

  // Rpt: the report we send. Shown from the moment it is (or is about to be) on air.
  bool const rptShown = !s.rptSent.empty ()
      && (s.reportSent || s.rReportSent || logged || step >= static_cast<int> (QsoStep::Report));
  if (rptShown) v.boxes[1].value = stripMinus (s.rptSent);

  // R-Rpt: the report we received.
  if (!s.rptRcvd.empty ()) v.boxes[2].value = "R" + stripMinus (s.rptRcvd);

  // RR73: what was exchanged at the end.
  {
    std::string const last = stripLastWord (s.nextTxMessage);
    if (logged || s.rr73Sent || step == static_cast<int> (QsoStep::RR73))
      {
        if (stripIsEndToken (last)) v.boxes[3].value = last;
        else if (logged || s.rr73Sent) v.boxes[3].value = "\xE2\x9C\x93";
        else v.boxes[3].value = "RR73";
      }
  }

  // Log: check mark and log time.
  if (logged)
    {
      std::string const t = stripHhMm (s.timeOffUtcSec);
      v.boxes[4].value = t.empty () ? "\xE2\x9C\x93" : "\xE2\x9C\x93 " + t;
    }

  // Try badge on the current box.
  if (cur >= 0 && cur < 5 && !s.paused)
    {
      int const tries = s.tries < 1 ? 1 : s.tries;
      v.boxes[cur].badge = std::to_string (tries) + "/" + std::to_string (maxTries);
    }

  // One text line: exactly what goes out.
  if (s.paused) v.txLine = "Paused (right-click to resume)";
  else if (!s.nextTxMessage.empty ()) v.txLine = "TX: " + s.nextTxMessage;
  else if (logged) v.txLine = "Logged";
  else v.txLine = "(idle)";
  return v;
}

} // namespace omnijt

#endif
