// JTverse, GPL-3, derived from WSJT-X/WSJT-Z

#include "LogQueue.hpp"

#include <cstdio>
#include <ctime>
#include <sstream>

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
