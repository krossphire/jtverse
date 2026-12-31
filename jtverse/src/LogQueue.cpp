// JTverse, GPL-3, derived from WSJT-X/WSJT-Z

#include "jtverse/src/LogQueue.hpp"

#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <vector>

namespace omnijt {

namespace {

void formatUtcDateTime (int64_t utcSec, std::string& yyyymmdd, std::string& hhmmss)
{
  std::time_t t = static_cast<std::time_t> (utcSec);
  std::tm gm {};
#if defined(_WIN32)
  gmtime_s (&gm, &t);
#else
  gmtime_r (&t, &gm);
#endif
  char dBuf[16] {};
  char tBuf[16] {};
  std::strftime (dBuf, sizeof (dBuf), "%Y%m%d", &gm);
  std::strftime (tBuf, sizeof (tBuf), "%H%M%S", &gm);
  yyyymmdd = dBuf;
  hhmmss = tBuf;
}

void appendField (std::ostringstream& oss, char const * name, std::string const& val)
{
  if (val.empty ()) return;
  oss << '<' << name << ':' << val.size () << '>' << val << ' ';
}

} // namespace

LogQueue::LogQueue (int spacingMs)
  : spacingMs_ {spacingMs < 0 ? 0 : spacingMs}
{
}

void LogQueue::setSpacingMs (int spacingMs)
{
  spacingMs_ = spacingMs < 0 ? 0 : spacingMs;
}

bool LogQueue::enqueue (CompletedQso const& qso)
{
  auto key = qso.dedupeKey ();
  if (!seenKeys_.insert (key).second)
    {
      return false;
    }
  queue_.push_back (qso);
  return true;
}

bool LogQueue::pollReady (int64_t nowMs, CompletedQso& out)
{
  if (queue_.empty ()) return false;
  if (hasReleased_ && (nowMs - lastReleaseMs_) < static_cast<int64_t> (spacingMs_))
    {
      return false;
    }
  out = queue_.front ();
  queue_.pop_front ();
  hasReleased_ = true;
  lastReleaseMs_ = nowMs;
  return true;
}

void LogQueue::clear ()
{
  queue_.clear ();
  seenKeys_.clear ();
  hasReleased_ = false;
  lastReleaseMs_ = 0;
}

std::vector<CompletedQso> LogQueue::peekPendingLive () const
{
  std::vector<CompletedQso> out;
  for (auto const& q : queue_)
    {
      if (q.live && !q.call.empty ())
        {
          out.push_back (q);
        }
    }
  return out;
}

std::vector<CompletedQso> LogQueue::drainPendingLive ()
{
  std::vector<CompletedQso> out;
  while (!queue_.empty ())
    {
      CompletedQso q = queue_.front ();
      queue_.pop_front ();
      if (q.live && !q.call.empty ())
        {
          out.push_back (std::move (q));
        }
    }
  return out;
}

namespace {

std::string sanitizeField (std::string s)
{
  for (char& c : s)
    {
      if (c == '\t' || c == '\r' || c == '\n') c = ' ';
    }
  return s;
}

} // namespace

bool LogQueue::savePendingLiveFile (std::string const& path,
                                    std::vector<CompletedQso> const& qsos)
{
  std::vector<CompletedQso> liveOnly;
  std::unordered_set<std::string> seen;
  for (auto const& q : qsos)
    {
      if (!q.live || q.call.empty ()) continue;
      if (!seen.insert (q.dedupeKey ()).second) continue;
      liveOnly.push_back (q);
    }
  if (liveOnly.empty ())
    {
      std::remove (path.c_str ());
      return true;
    }
  std::ofstream ofs (path, std::ios::out | std::ios::trunc);
  if (!ofs.is_open ()) return false;
  for (auto const& q : liveOnly)
    {
      ofs << sanitizeField (q.call) << '\t'
          << sanitizeField (q.grid) << '\t'
          << sanitizeField (q.country) << '\t'
          << sanitizeField (q.rptSent) << '\t'
          << sanitizeField (q.rptRcvd) << '\t'
          << sanitizeField (q.band) << '\t'
          << sanitizeField (q.mode) << '\t'
          << q.distanceKm << '\t'
          << q.freqHz << '\t'
          << q.timeOnUtcSec << '\t'
          << q.timeOffUtcSec << '\t'
          << q.dialFreqHz << '\t'
          << (q.live ? 1 : 0) << '\t'
          << q.txFreqHz << '\n';   // L2: optional 14th column, per-stream TX offset
    }
  ofs.flush ();
  return ofs.good ();
}

std::vector<CompletedQso> LogQueue::loadPendingLiveFile (
  std::string const& path,
  std::unordered_set<std::string> const& existingDedupeKeys)
{
  std::vector<CompletedQso> out;
  std::ifstream ifs (path);
  if (!ifs.is_open ()) return out;
  std::unordered_set<std::string> seen = existingDedupeKeys;
  std::string line;
  while (std::getline (ifs, line))
    {
      if (line.empty ()) continue;
      std::vector<std::string> cols;
      std::stringstream ss (line);
      std::string item;
      while (std::getline (ss, item, '\t'))
        {
          cols.push_back (item);
        }
      if (cols.size () < 13) continue;
      int liveFlag = 0;
      try { liveFlag = std::stoi (cols[12]); } catch (...) { continue; }
      if (!liveFlag) continue;

      CompletedQso q;
      q.call = cols[0];
      q.grid = cols[1];
      q.country = cols[2];
      q.rptSent = cols[3];
      q.rptRcvd = cols[4];
      q.band = cols[5];
      q.mode = cols[6];
      try
        {
          q.distanceKm = std::stod (cols[7]);
          q.freqHz = std::stoi (cols[8]);
          q.timeOnUtcSec = std::stoll (cols[9]);
          q.timeOffUtcSec = std::stoll (cols[10]);
          q.dialFreqHz = std::stoll (cols[11]);
          if (cols.size () >= 14) q.txFreqHz = std::stoi (cols[13]);   // L2
        }
      catch (...)
        {
          continue;
        }
      q.live = true;
      if (q.call.empty ()) continue;
      if (!seen.insert (q.dedupeKey ()).second) continue;
      out.push_back (std::move (q));
    }
  return out;
}

std::vector<CompletedQso> LogQueue::loadPendingLiveFile (
  std::string const& path,
  WorkedIndex const& existingLog,
  int64_t matchWindowSec)
{
  auto loaded = loadPendingLiveFile (path);
  std::vector<CompletedQso> out;
  out.reserve (loaded.size ());
  for (auto& q : loaded)
    {
      int64_t const qsoTime = q.timeOffUtcSec > 0 ? q.timeOffUtcSec : q.timeOnUtcSec;
      if (qsoTime > 0 && existingLog.hasWorkedNear (q.call, q.band, q.mode, qsoTime, matchWindowSec))
        {
          continue;
        }
      out.push_back (std::move (q));
    }
  return out;
}

std::string LogQueue::formatAdifRecord (CompletedQso const& qso,
                                        std::string const& myCall,
                                        std::string const& myGrid,
                                        double dialFreqMHz)
{
  std::string dateOn, timeOn, dateOff, timeOff;
  formatUtcDateTime (qso.timeOnUtcSec, dateOn, timeOn);
  formatUtcDateTime (qso.timeOffUtcSec > 0 ? qso.timeOffUtcSec : qso.timeOnUtcSec, dateOff, timeOff);

  char freqBuf[32];
  double totalMHz = dialFreqMHz + (qso.freqHz / 1e6);
  std::snprintf (freqBuf, sizeof (freqBuf), "%.6f", totalMHz);

  std::ostringstream oss;
  appendField (oss, "call", qso.call);
  appendField (oss, "gridsquare", qso.grid);
  appendField (oss, "mode", qso.mode);
  appendField (oss, "rst_sent", qso.rptSent);
  appendField (oss, "rst_rcvd", qso.rptRcvd);
  appendField (oss, "qso_date", dateOn);
  appendField (oss, "time_on", timeOn);
  appendField (oss, "qso_date_off", dateOff);
  appendField (oss, "time_off", timeOff);
  appendField (oss, "band", qso.band);
  if (dialFreqMHz > 0.0)
    {
      appendField (oss, "freq", freqBuf);
    }
  appendField (oss, "station_callsign", myCall);
  appendField (oss, "my_gridsquare", myGrid);
  oss << "<eor>";
  return oss.str ();
}

} // namespace omnijt
