// JTverse, GPL-3, derived from WSJT-X/WSJT-Z

#include "jtverse/src/DuplicateRules.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace omnijt {

namespace {
std::string up (std::string s)
{
  for (auto& c : s) c = static_cast<char> (std::toupper (static_cast<unsigned char> (c)));
  return s;
}
std::string trim (std::string const& s)
{
  size_t b = 0, e = s.size ();
  while (b < e && std::isspace (static_cast<unsigned char> (s[b]))) ++b;
  while (e > b && std::isspace (static_cast<unsigned char> (s[e - 1]))) --e;
  return s.substr (b, e - b);
}
// days from civil, Howard Hinnant
int64_t daysFromCivil (int64_t y, int m, int d)
{
  y -= m <= 2;
  int64_t const era = (y >= 0 ? y : y - 399) / 400;
  int64_t const yoe = y - era * 400;
  int64_t const doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int64_t const doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}
bool allDigits (std::string const& s)
{
  if (s.empty ()) return false;
  for (char c : s) if (!std::isdigit (static_cast<unsigned char> (c))) return false;
  return true;
}
} // namespace

std::string normalizeCall (std::string const& call)
{
  // Exact call as decoded or logged: only upper-case, trim and strip hash
  // brackets. K1ABC/P, K1ABC/QRP, VE3/K1ABC and K1ABC are different stations.
  std::string s = up (trim (call));
  if (s.size () >= 2 && s.front () == '<' && s.back () == '>') s = trim (s.substr (1, s.size () - 2));
  // Drop trailing punctuation sometimes attached to decoded calls.
  while (!s.empty () && (s.back () == ',' || s.back () == ';')) s.pop_back ();
  return s;
}

std::string qrzBaseCall (std::string const& call)
{
  std::string s = normalizeCall (call);
  auto const slash = s.find ('/');
  if (slash != std::string::npos)
    {
      std::string const left = s.substr (0, slash);
      std::string right = s.substr (slash + 1);
      auto const slash2 = right.find ('/');
      if (slash2 != std::string::npos) right = right.substr (0, slash2);
      s = (right.size () >= left.size ()) ? right : left;
    }
  return s;
}

bool withinPotaGuard (int64_t workedUtcSec, int64_t nowUtcSec)
{
  if (workedUtcSec < 0) return false;
  return nowUtcSec - workedUtcSec < kPotaGuardSeconds;
}

std::vector<int> dupeWindowChoices ()
{
  return {1, 2, 3, 7, 30, 60, 90, 365, 0};
}

std::vector<int> cooldownChoices () { return {0, 5, 10, 15, 30}; }

int sanitizeCooldownMinutes (int minutes)
{
  for (int c : cooldownChoices ()) if (c == minutes) return minutes;
  return 10;   // default cool-down: 10 minutes
}

int sanitizeDupeWindowDays (int days)
{
  for (int c : dupeWindowChoices ()) if (c == days) return days;
  return 30;   // default dupe window: 30 days (Andrew, Dec 29)
}

std::string dupeWindowLabel (int days)
{
  switch (days)
    {
    case 0: return "Never (anytime in log)";
    case 1: return "1 day";
    case 7: return "1 week";
    default: return std::to_string (days) + " days";
    }
}

int64_t dupeWindowSeconds (int days)
{
  if (days <= 0) return 0;
  return static_cast<int64_t> (days) * 86400;
}

bool withinDupeWindow (int64_t workedUtcSec, int64_t nowUtcSec, int windowDays)
{
  if (workedUtcSec < 0) return false;
  if (windowDays <= 0) return true;          // Never: any past QSO counts
  int64_t const elapsed = nowUtcSec - workedUtcSec;
  if (elapsed < 0) return true;              // clock skew: treat as just worked
  return elapsed <= dupeWindowSeconds (windowDays);
}

std::string relativeAgo (int64_t thenUtcSec, int64_t nowUtcSec)
{
  int64_t s = nowUtcSec - thenUtcSec;
  if (thenUtcSec < 0) return "earlier";
  if (s < 60) return "just now";
  auto plural = [] (int64_t n, char const * unit) {
    return std::to_string (n) + " " + unit + (n == 1 ? "" : "s") + " ago";
  };
  if (s < 3600) return plural (s / 60, "minute");
  if (s < 86400) return plural (s / 3600, "hour");
  if (s < 14 * 86400) return plural (s / 86400, "day");
  if (s < 60 * 86400) return plural (s / (7 * 86400), "week");
  if (s < 730 * 86400) return plural (s / (30 * 86400), "month");
  return plural (s / (365 * 86400), "year");
}

std::string utcHhMm (int64_t utcSec)
{
  int64_t sod = utcSec % 86400;
  if (sod < 0) sod += 86400;
  char buf[8];
  std::snprintf (buf, sizeof buf, "%02d:%02d", static_cast<int> (sod / 3600), static_cast<int> ((sod % 3600) / 60));
  return buf;
}

void RecentList::add (RecentEntry const& e)
{
  RecentEntry c = e;
  c.baseCall = normalizeCall (e.call);
  items_.push_front (c);
  while (items_.size () > kMaxStored) items_.pop_back ();
  ++sessionQsos_;
  if (e.newDxcc) ++sessionNewDxcc_;
}

std::vector<RecentEntry> RecentList::chips (int count) const
{
  count = std::max (3, std::min (6, count));
  std::vector<RecentEntry> out;
  for (auto const& e : items_)
    {
      if (static_cast<int> (out.size ()) >= count) break;
      out.push_back (e);
    }
  return out;
}

int RecentList::findChip (std::string const& call, int count) const
{
  auto const base = normalizeCall (call);
  auto const c = chips (count);
  for (size_t i = 0; i < c.size (); ++i) if (c[i].baseCall == base) return static_cast<int> (i);
  return -1;
}

void RecentList::clear ()
{
  items_.clear ();
  sessionQsos_ = 0;
  sessionNewDxcc_ = 0;
}

DupeArm::Result DupeArm::click (std::string const& call, int64_t nowSec)
{
  std::string const base = normalizeCall (call);
  if (!armedCall_.empty () && armedCall_ == base && nowSec - armedAt_ <= kArmSeconds && nowSec >= armedAt_)
    {
      reset ();
      return Result::Confirmed;
    }
  armedCall_ = base;
  armedAt_ = nowSec;
  return Result::Armed;
}

bool DupeArm::armed (int64_t nowSec) const
{
  return !armedCall_.empty () && nowSec - armedAt_ <= kArmSeconds;
}

std::string WorkedIndex::key (std::string const& call, std::string const& band, std::string const& mode)
{
  return normalizeCall (call) + "|" + up (trim (band)) + "|" + up (trim (mode));
}

void WorkedIndex::note (std::string const& call, std::string const& band, std::string const& mode, int64_t utcSec)
{
  if (normalizeCall (call).empty ()) return;
  auto const k = key (call, band, mode);
  auto it = last_.find (k);
  if (it == last_.end () || utcSec > it->second) last_[k] = utcSec;
  times_[k].push_back (utcSec);
}

int64_t WorkedIndex::lastWorked (std::string const& call, std::string const& band, std::string const& mode) const
{
  auto it = last_.find (key (call, band, mode));
  return it == last_.end () ? -1 : it->second;
}

int64_t WorkedIndex::dupeWorkedAt (std::string const& call, std::string const& band, std::string const& mode,
                                  int64_t nowUtcSec, int windowDays) const
{
  int64_t const t = lastWorked (call, band, mode);
  return withinDupeWindow (t, nowUtcSec, windowDays) ? t : -1;
}

bool WorkedIndex::hasWorkedNear (std::string const& call, std::string const& band, std::string const& mode,
                                 int64_t utcSec, int64_t windowSec) const
{
  if (utcSec <= 0) return false;
  auto it = times_.find (key (call, band, mode));
  if (it == times_.end ()) return false;
  int64_t const w = windowSec < 0 ? 0 : windowSec;
  for (int64_t t : it->second)
    {
      int64_t const diff = t >= utcSec ? (t - utcSec) : (utcSec - t);
      if (diff <= w) return true;
    }
  return false;
}

int64_t adifUtc (std::string const& qsoDate, std::string const& time)
{
  std::string const d = trim (qsoDate);
  if (d.size () != 8 || !allDigits (d)) return -1;
  int const y = std::stoi (d.substr (0, 4));
  int const m = std::stoi (d.substr (4, 2));
  int const dd = std::stoi (d.substr (6, 2));
  if (m < 1 || m > 12 || dd < 1 || dd > 31) return -1;
  std::string t = trim (time);
  int hh = 0, mi = 0, ss = 0;
  if ((t.size () == 4 || t.size () == 6) && allDigits (t))
    {
      hh = std::stoi (t.substr (0, 2));
      mi = std::stoi (t.substr (2, 2));
      if (t.size () == 6) ss = std::stoi (t.substr (4, 2));
    }
  if (hh > 23 || mi > 59 || ss > 60) return -1;
  return daysFromCivil (y, m, dd) * 86400 + hh * 3600 + mi * 60 + ss;
}

} // namespace omnijt
