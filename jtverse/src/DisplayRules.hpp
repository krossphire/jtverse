// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// alpha11 UI helpers (Qt-free): decode-pass dedupe decisions, slot card text,
// and the "Finishing N QSO(s)..." note.

#ifndef OMNIJT_ALPHA11_UI_HPP_
#define OMNIJT_ALPHA11_UI_HPP_

#include "jtverse/src/MultiQsoSequencer.hpp"

#include <map>
#include <cctype>
#include <string>
#include <vector>

namespace omnijt {

// ---------------------------------------------------------------- decode dedupe
// The FT8 multithreaded decoder (and FT4) can report the same transmission in an
// early pass and again in the final pass, sometimes with a slightly different SNR.
// Show it once per window and keep the better SNR.

enum class DecodeShow { Show, Suppress, UpdateSnr };

struct DecodeDedupeDecision {
  DecodeShow action = DecodeShow::Show;
  int previousSnr = -99;   // SNR currently displayed (for UpdateSnr)
  int bestSnr = -99;       // SNR to display after this decision
};

class DecodePassDeduper
{
public:
  // window: 0 = Band Activity, 1 = Rx Frequency.
  // period: decode time field ("232445"), message: decoded message text.
  DecodeDedupeDecision decide (int window, std::string const& period, std::string const& message,
                               int /*freqHz*/, int snr)
  {
    DecodeDedupeDecision d;
    if (period != period_)
      {
        seen_.clear ();
        period_ = period;
      }
    std::string const key = std::to_string (window) + "|" + squash (message);
    auto it = seen_.find (key);
    if (it == seen_.end ())
      {
        seen_[key] = snr;
        d.action = DecodeShow::Show;
        d.bestSnr = snr;
        return d;
      }
    d.previousSnr = it->second;
    if (snr > it->second)
      {
        it->second = snr;
        d.action = DecodeShow::UpdateSnr;
        d.bestSnr = snr;
      }
    else
      {
        d.action = DecodeShow::Suppress;
        d.bestSnr = it->second;
      }
    return d;
  }

  void reset () { seen_.clear (); period_.clear (); }

private:
  static std::string squash (std::string const& s)
  {
    std::string out;
    bool space = false;
    for (char c : s)
      {
        if (c == ' ' || c == '\t') { space = true; continue; }
        if (space && !out.empty ()) out += ' ';
        space = false;
        out += static_cast<char> (std::toupper (static_cast<unsigned char> (c)));
      }
    return out;
  }

  std::map<std::string, int> seen_;
  std::string period_;
};

// ---------------------------------------------------------------- slot cards

// Message the slot is expected to send on its next transmission after the
// current one, assuming the partner answers normally. Empty when unknown or done.
inline std::string followingTxMessage (QsoSlot const& s, std::string const& myCall)
{
  if (s.isEmpty () || s.call.empty () || s.step == QsoStep::Logged) return {};
  std::string const head = s.call + " " + myCall + " ";
  switch (s.step)
    {
    case QsoStep::Grid:    return head + (s.rptSent.empty () ? std::string ("-00") : s.rptSent);
    case QsoStep::Report:  return head + "RR73";
    case QsoStep::RReport: return head + "73";
    case QsoStep::RR73:    return {};
    default: return {};
    }
}

// ---------------------------------------------------------------- finishing note

// Active QSOs (not empty, not logged) held in slots.
inline int activeQsoCount (std::vector<QsoSlot> const& qslots)
{
  int n = 0;
  for (auto const& s : qslots)
    if (!s.isEmpty () && s.step != QsoStep::Logged) ++n;
  return n;
}

// "Finishing 1 QSO..." / "Finishing 2 QSOs..." while extra slots drain after Max
// QSOs was lowered; empty when not draining.
inline std::string finishingNote (int maxQsos, int effectiveMaxQsos, std::vector<QsoSlot> const& qslots)
{
  if (effectiveMaxQsos <= maxQsos) return {};
  int const n = activeQsoCount (qslots);
  if (n <= 0) return {};
  return "Finishing " + std::to_string (n) + (n == 1 ? " QSO\xE2\x80\xA6" : " QSOs\xE2\x80\xA6");
}

// ---------------------------------------------------------------- startup geometry/state guard

// Qt's QWidget::saveGeometry() writes magic 0x01d9d0cb followed by major/minor version.
inline bool isValidQtGeometry (unsigned char const * data, std::size_t len)
{
  if (!data || len < 20 || len > 4096) return false;
  if (data[0] != 0x01 || data[1] != 0xd9 || data[2] != 0xd0 || data[3] != 0xcb) return false;
  unsigned int const major = (static_cast<unsigned int> (data[4]) << 8) | static_cast<unsigned int> (data[5]);
  return major >= 1 && major <= 4;
}

// Qt's QMainWindow::saveState() writes QDataStream magic 0x000000ff.
inline bool isValidQtMainWindowState (unsigned char const * data, std::size_t len)
{
  if (!data || len < 16 || len > 65536) return false;
  return data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x00 && data[3] == 0xff;
}

// Qt's QSplitter::saveState() writes QDataStream magic 0x000000ff.
inline bool isValidQtSplitterState (unsigned char const * data, std::size_t len)
{
  if (!data || len < 12 || len > 4096) return false;
  return data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x00 && data[3] == 0xff;
}


// ---------------------------------------------------------------- dial move debounce
// alpha14 item 1: warn once per settled >= 100 Hz dial move on the same band/mode
// without clearing slots, stopping TX, or disarming Enable Tx.
class DialMoveDebouncer
{
public:
  explicit DialMoveDebouncer (int64_t thresholdHz = 100, int64_t settleMs = 800)
    : thresholdHz_ (thresholdHz), settleMs_ (settleMs) {}

  void reset (int64_t dialHz = 0)
  {
    settledDialHz_ = dialHz;
    pendingDialHz_ = 0;
    pendingSinceMs_ = 0;
  }

  // Returns the absolute settled delta in Hz once per settled move >= thresholdHz_,
  // or 0 while still moving, below threshold, or jittering back within threshold.
  int64_t update (int64_t dialHz, int64_t nowMs)
  {
    if (dialHz <= 0) return 0;
    if (settledDialHz_ <= 0)
      {
        settledDialHz_ = dialHz;
        pendingDialHz_ = 0;
        pendingSinceMs_ = 0;
        return 0;
      }
    int64_t const delta = dialHz >= settledDialHz_
      ? (dialHz - settledDialHz_)
      : (settledDialHz_ - dialHz);
    if (delta < thresholdHz_)
      {
        pendingDialHz_ = 0;
        pendingSinceMs_ = 0;
        return 0;
      }
    if (dialHz != pendingDialHz_)
      {
        pendingDialHz_ = dialHz;
        pendingSinceMs_ = nowMs;
        return 0;
      }
    if (nowMs - pendingSinceMs_ >= settleMs_)
      {
        settledDialHz_ = dialHz;
        pendingDialHz_ = 0;
        pendingSinceMs_ = 0;
        return delta;
      }
    return 0;
  }

  int64_t settledDialHz () const { return settledDialHz_; }

private:
  int64_t thresholdHz_ {100};
  int64_t settleMs_ {800};
  int64_t settledDialHz_ {0};
  int64_t pendingDialHz_ {0};
  int64_t pendingSinceMs_ {0};
};

} // namespace omnijt

#endif
