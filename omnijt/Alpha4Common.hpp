// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// alpha4: Qt-free helpers shared by the sequencer, the Recent row, the alert
// area and the manual click-to-add logic: callsign normalization for dupe
// matching, the configurable dupe window, relative-time wording, the Recent
// list, the two-click manual dupe arm, and the manual dupe lookup.

#ifndef OMNIJT_ALPHA4_COMMON_HPP_
#define OMNIJT_ALPHA4_COMMON_HPP_

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace omnijt {

// Dupe matching key: upper-case, trim and strip <...> hash brackets. The call
// itself is kept exactly, so K1ABC/P, K1ABC/QRP and VE3/K1ABC differ from K1ABC.
std::string normalizeCall (std::string const& call);
// Base call used only to open the station's QRZ page.
std::string qrzBaseCall (std::string const& call);

// CQ POTA stations are exempt from the automation dupe window, but automation
// won't rework the same POTA call on the same band and mode within 2 hours.
constexpr int64_t kPotaGuardSeconds = 2 * 3600;
bool withinPotaGuard (int64_t workedUtcSec, int64_t nowUtcSec);

// Dupe window choices, in days. 0 = "Never (anytime in log)".
std::vector<int> dupeWindowChoices ();
// tweaks: abandoned-station cool-down choices in minutes (0 = Off).
std::vector<int> cooldownChoices ();
int sanitizeCooldownMinutes (int minutes);
int sanitizeDupeWindowDays (int days);
// "1 day", "2 days", "1 week", "30 days", "Never (anytime in log)".
std::string dupeWindowLabel (int days);
// Seconds; 0 means unlimited (window 0).
int64_t dupeWindowSeconds (int days);

// True when a QSO at workedUtcSec is inside the dupe window ending at nowUtcSec.
bool withinDupeWindow (int64_t workedUtcSec, int64_t nowUtcSec, int windowDays);

// "just now", "5 minutes ago", "4 hours ago", "3 days ago", "2 weeks ago".
std::string relativeAgo (int64_t thenUtcSec, int64_t nowUtcSec);

// "HH:MM" UTC.
std::string utcHhMm (int64_t utcSec);

struct RecentEntry {
  std::string call;       // as worked (may carry /P etc.)
  std::string baseCall;   // normalizeCall (call): exact call, upper-cased
  std::string band;
  std::string mode;
  std::string grid;
  std::string country;
  std::string rptSent;
  std::string rptRcvd;
  double distanceKm = 0.0;
  int64_t timeUtcSec = 0;
  bool newDxcc = false;
  bool newBand = false;
  bool newCall = false;
};

// Running list of completed QSOs, newest first, capped at 6 stored.
class RecentList {
public:
  static constexpr size_t kMaxStored = 6;
  void add (RecentEntry const& e);
  std::vector<RecentEntry> chips (int count) const;   // newest first, at most count (3..6)
  std::deque<RecentEntry> const& all () const { return items_; }
  int sessionQsos () const { return sessionQsos_; }
  int sessionNewDxcc () const { return sessionNewDxcc_; }
  // Index (in chips(count)) of the newest chip matching the base call, or -1.
  int findChip (std::string const& call, int count) const;
  void clear ();
private:
  std::deque<RecentEntry> items_;
  int sessionQsos_ = 0;
  int sessionNewDxcc_ = 0;
};

// Two-click manual dupe override. First double-click on a dupe arms it and
// only warns; a second double-click on the same base call within 30 s confirms.
// Any other click or the timeout resets the arm.
class DupeArm {
public:
  static constexpr int64_t kArmSeconds = 30;
  enum class Result { Armed, Confirmed };
  Result click (std::string const& call, int64_t nowSec);
  void reset () { armedCall_.clear (); armedAt_ = 0; }
  bool armed (int64_t nowSec) const;
  std::string const& armedCall () const { return armedCall_; }
private:
  std::string armedCall_;
  int64_t armedAt_ = 0;
};

// Last-worked times per base call, band and mode (pre-indexed; O(log n) lookup).
class WorkedIndex {
public:
  static std::string key (std::string const& call, std::string const& band, std::string const& mode);
  void note (std::string const& call, std::string const& band, std::string const& mode, int64_t utcSec);
  // Latest worked time, or -1 if never.
  int64_t lastWorked (std::string const& call, std::string const& band, std::string const& mode) const;
  // Latest worked time if it is inside the dupe window, else -1.
  int64_t dupeWorkedAt (std::string const& call, std::string const& band, std::string const& mode,
                        int64_t nowUtcSec, int windowDays) const;
  // G10: true if any logged QSO for (call, band, mode) has timestamp within
  // +/-windowSec of utcSec (so earlier/later QSOs with the same station do
  // not wrongly suppress or allow a replay).
  bool hasWorkedNear (std::string const& call, std::string const& band, std::string const& mode,
                      int64_t utcSec, int64_t windowSec = 120) const;
  void clear () { last_.clear (); times_.clear (); }
  size_t size () const { return last_.size (); }
private:
  std::map<std::string, int64_t> last_;
  std::map<std::string, std::vector<int64_t>> times_;
};

// Parse ADIF QSO_DATE (YYYYMMDD) + TIME_ON/TIME_OFF (HHMM or HHMMSS) to Unix UTC.
// Returns -1 if the date is unusable. Missing time counts as 00:00:00.
int64_t adifUtc (std::string const& qsoDate, std::string const& time);

} // namespace omnijt

#endif
