// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// LogQueue: FIFO QSO logging queue with configurable spacing (default 2 s)
// and deduplication guard so simultaneous multi-QSO completions are released
// one at a time without overwhelming external loggers (e.g. QLog).

#ifndef OMNIJT_LOG_QUEUE_HPP_
#define OMNIJT_LOG_QUEUE_HPP_

#include "MultiQsoSequencer.hpp"

#include <cstdint>
#include <deque>
#include <string>
#include <unordered_set>

namespace omnijt {

class LogQueue {
public:
  explicit LogQueue (int spacingMs = 2000);

  void setSpacingMs (int spacingMs);
  int spacingMs () const { return spacingMs_; }

  // Enqueue a completed QSO. Returns false if rejected by the dedupe guard.
  bool enqueue (CompletedQso const& qso);

  // Release the next queued QSO if at least spacingMs have elapsed since the
  // previous release (or immediately for the first QSO).
  bool pollReady (int64_t nowMs, CompletedQso& out);

  size_t pending () const { return queue_.size (); }
  CompletedQso const* front () const { return queue_.empty () ? nullptr : &queue_.front (); }
  void clear ();

  // Format a single ADIF record preserving real QSO_DATE/TIME_ON/TIME_OFF.
  static std::string formatAdifRecord (CompletedQso const& qso,
                                       std::string const& myCall,
                                       std::string const& myGrid,
                                       double dialFreqMHz);

private:
  int spacingMs_ = 2000;
  bool hasReleased_ = false;
  int64_t lastReleaseMs_ = 0;
  std::deque<CompletedQso> queue_;
  std::unordered_set<std::string> seenKeys_;
};

} // namespace omnijt

#endif // OMNIJT_LOG_QUEUE_HPP_
