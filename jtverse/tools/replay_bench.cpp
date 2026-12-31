// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// replay_bench: TEST-ONLY offline QSO-rate benchmark. Replays real ALL.TXT
// decode logs through the real MultiQsoSequencer. Never built into the app,
// no UI, no radio access. See omnijt/tools/REPLAY_BENCH_README.md.

#include "jtverse/src/MultiQsoSequencer.hpp"
#include "jtverse/src/Slot3Level.hpp"
#include "jtverse/src/ReportCompensation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace omnijt;

namespace {

constexpr int kPeriod = 15;

std::string strip (std::string s)
{
  while (!s.empty () && (s.back () == '\r' || s.back () == ' ')) s.pop_back ();
  if (s.size () >= 2 && s.front () == '<' && s.back () == '>') s = s.substr (1, s.size () - 2);
  for (auto& c : s) c = static_cast<char> (std::toupper (static_cast<unsigned char> (c)));
  return s;
}

std::vector<std::string> toks (std::string const& s)
{
  std::istringstream is (s);
  std::vector<std::string> v;
  std::string t;
  while (is >> t) v.push_back (t);
  return v;
}

bool isAnnot (std::string const& t)
{
  return t.size () == 2 && t[0] == 'a' && std::isdigit (static_cast<unsigned char> (t[1]));
}

// seconds since 2000-01-01 (monotonic enough across the two days)
int64_t stampSec (std::string const& st)
{
  if (st.size () < 13) return -1;
  int yy = std::atoi (st.substr (0, 2).c_str ());
  int mm = std::atoi (st.substr (2, 2).c_str ());
  int dd = std::atoi (st.substr (4, 2).c_str ());
  int H = std::atoi (st.substr (7, 2).c_str ());
  int M = std::atoi (st.substr (9, 2).c_str ());
  int S = std::atoi (st.substr (11, 2).c_str ());
  static int const cum[] = {0,31,59,90,120,151,181,212,243,273,304,334};
  int64_t days = (yy - 26) * 365 + cum[mm - 1] + dd;
  return days * 86400 + H * 3600 + M * 60 + S;
}

std::string hms (int64_t s)
{
  int64_t d = ((s % 86400) + 86400) % 86400;
  char b[16];
  std::snprintf (b, sizeof b, "%02d:%02d:%02d", int (d / 3600), int ((d / 60) % 60), int (d % 60));
  return b;
}

int parityOf (int64_t s) { return static_cast<int> (((s % 60) + 60) % 60 / kPeriod) % 2; }

struct Line {
  int64_t t;
  bool tx;
  int snr;
  double dt;
  int freq;
  std::string msg;
  bool late = false;
  size_t order;
};

struct Decode {
  DecodedInput in;
  bool late;
};

struct Period {
  int64_t t;
  std::vector<Decode> rx;
  bool realTx = false;
  std::vector<std::string> realTxMsgs;
};

struct Log {
  std::map<int64_t, Period> periods;
  std::string band;
  // Imported log (wsjtx.log): (call, band) -> QSO end times, seconds.
  std::map<std::string, std::vector<int64_t>> logbook;
};

void loadLogbook (Log& a, Log& b, std::string const& path)
{
  std::ifstream f (path);
  std::string line;
  while (std::getline (f, line))
    {
      std::vector<std::string> c;
      std::string cur;
      for (char ch : line) { if (ch == ',') { c.push_back (cur); cur.clear (); } else if (ch != '\r') cur.push_back (ch); }
      c.push_back (cur);
      if (c.size () < 8 || c[7] != "FT8") continue;
      std::string band = c[6].rfind ("14.", 0) == 0 ? "20m" : c[6].rfind ("3.", 0) == 0 ? "80m" : "";
      if (band.empty ()) continue;
      std::string d = c[2], h = c[3];
      if (d.size () < 10 || h.size () < 8) continue;
      std::string st = d.substr (2, 2) + d.substr (5, 2) + d.substr (8, 2) + "_" + h.substr (0, 2) + h.substr (3, 2) + h.substr (6, 2);
      std::string key = strip (c[4]) + "|" + band;
      a.logbook[key].push_back (stampSec (st));
      b.logbook[key].push_back (stampSec (st));
    }
}

// Completed QSOs from the JTverse event logs, including ones that never
// reached wsjtx.log (e.g. KE2GVJ 05:38). Session dupe memory knew them.
void loadEvents (Log& a, Log& b, std::string const& path)
{
  std::ifstream f (path);
  std::string line;
  auto field = [] (std::string const& l, std::string const& k) {
    auto p = l.find ("\"" + k + "\":\"");
    if (p == std::string::npos) return std::string ();
    p += k.size () + 4;
    auto q = l.find ('"', p);
    return q == std::string::npos ? std::string () : l.substr (p, q - p);
  };
  std::set<std::string> seen;
  while (std::getline (f, line))
    {
      if (line.find ("\"type\":\"complete\"") == std::string::npos) continue;
      std::string ts = field (line, "ts"), call = field (line, "call"), band = field (line, "band");
      if (ts.size () < 19 || (band != "20m" && band != "80m")) continue;
      std::string st = ts.substr (2, 2) + ts.substr (5, 2) + ts.substr (8, 2) + "_" + ts.substr (11, 2) + ts.substr (14, 2) + ts.substr (17, 2);
      std::string key = strip (call) + "|" + band;
      if (!seen.insert (key + st).second) continue;
      a.logbook[key].push_back (stampSec (st));
      b.logbook[key].push_back (stampSec (st));
    }
}

// Load ALL.TXT files, keep one band/mode, dedupe repeated decode-pass lines.
Log loadLogs (std::vector<std::string> const& files, std::string const& freqMhz, std::string const& mode)
{
  Log log;
  size_t order = 0;
  std::vector<Line> lines;
  for (auto const& f : files)
    {
      std::ifstream in (f);
      if (!in) { std::cerr << "cannot open " << f << "\n"; std::exit (2); }
      std::string l;
      while (std::getline (in, l))
        {
          auto p = toks (l);
          if (p.size () < 7 || p[0].size () < 13 || p[0][6] != '_') continue;
          if (p[1] != freqMhz || p[3] != mode) continue;
          if (p[2] != "Rx" && p[2] != "Tx") continue;
          Line x;
          x.t = stampSec (p[0]);
          x.tx = p[2] == "Tx";
          x.snr = std::atoi (p[4].c_str ());
          x.dt = std::atof (p[5].c_str ());
          x.freq = std::atoi (p[6].c_str ());
          std::vector<std::string> m;
          for (size_t i = 7; i < p.size (); ++i) if (!isAnnot (p[i])) m.push_back (p[i]);
          for (size_t i = 0; i < m.size (); ++i) { if (i) x.msg += ' '; x.msg += m[i]; }
          x.order = order++;
          lines.push_back (x);
        }
    }
  // Late decode: an Rx line of period P that appears in the file after a Tx
  // line of period P+15 (the next period). ALL.TXT is written as lines arrive.
  std::map<int64_t, size_t> firstTxPos;
  for (auto const& x : lines)
    if (x.tx && !firstTxPos.count (x.t)) firstTxPos[x.t] = x.order;
  for (auto& x : lines)
    {
      if (x.tx) continue;
      auto it = firstTxPos.find (x.t + kPeriod);
      if (it != firstTxPos.end () && it->second < x.order) x.late = true;
    }
  std::stable_sort (lines.begin (), lines.end (), [] (Line const& a, Line const& b) { return a.order < b.order; });
  for (auto const& x : lines)
    {
      auto& per = log.periods[x.t];
      per.t = x.t;
      if (x.tx)
        {
          per.realTx = true;
          if (std::find (per.realTxMsgs.begin (), per.realTxMsgs.end (), x.msg) == per.realTxMsgs.end ())
            per.realTxMsgs.push_back (x.msg);
          continue;
        }
      bool dup = false;
      for (auto& d : per.rx)
        if (d.in.rawMessage == x.msg)
          {
            dup = true;
            if (!x.late) d.late = false;      // seen in the early pass too
            if (x.snr > d.in.snr) d.in.snr = x.snr;
            break;
          }
      if (dup) continue;
      Decode d;
      d.late = x.late;
      if (!parseFt8Message (x.msg, d.in)) continue;
      d.in.snr = x.snr;
      d.in.freqHz = x.freq;
      d.in.periodParity = parityOf (x.t);
      per.rx.push_back (d);
    }
  // Behavioural late test: a reply addressed to K5PO in RX period P is late if
  // our TX in P+15 repeated exactly what we sent that station in P-15, i.e. the
  // reply did not change our next transmission. Catches late decodes that were
  // written to ALL.TXT before the TX line (VA3FDS 14:36:15).
  {
    std::map<int64_t, std::vector<std::string>> txm;
    for (auto const& x : lines) if (x.tx) txm[x.t].push_back (x.msg);
    auto toStation = [&] (int64_t t, std::string const& c) {
      std::set<std::string> out;
      for (auto const& m : txm[t]) { auto mt = toks (m); if (!mt.empty () && (mt[0] == "CQ" ? std::string ("CQ") : strip (mt[0])) == c) out.insert (m); }
      return out;
    };
    for (auto& x : lines)
      {
        if (x.tx || x.late) continue;
        auto tk = toks (x.msg);
        if (tk.size () < 2 || strip (tk[0]) != "K5PO") continue;
        std::string c = strip (tk[1]);
        auto prev = toStation (x.t - kPeriod, c);
        auto next = toStation (x.t + kPeriod, c);
        if (!prev.empty () && prev == next)
          {
            x.late = true;
            auto pit = log.periods.find (x.t);
            if (pit != log.periods.end ())
              for (auto& d : pit->second.rx) if (d.in.rawMessage == x.msg) d.late = true;
          }
      }
    // a message seen early in any copy stays early
    for (auto const& x : lines)
      if (!x.tx && !x.late)
        {
          auto pit = log.periods.find (x.t);
          if (pit != log.periods.end ())
            for (auto& d : pit->second.rx) if (d.in.rawMessage == x.msg) d.late = false;
        }
  }
  return log;
}

// ---- partner model -------------------------------------------------------

enum Stage { StNone = 0, StGrid = 1, StReport = 2, StRReport = 3, StRoger = 4 };

Stage stageOfKind (MessageKind k)
{
  switch (k)
    {
    case MessageKind::Grid: return StGrid;
    case MessageKind::Report: return StReport;
    case MessageKind::RReport: return StRReport;
    case MessageKind::RR73: case MessageKind::RRR: case MessageKind::SeventyThree: return StRoger;
    default: return StNone;
    }
}

struct StationModel {
  std::map<int, int> calledTries;    // hunt: our grid calls before first reply -> reply stage
  std::map<int, int> answeredTries;  // run: our answers to their call before their next msg -> stage
  int maxStage = 0;                  // furthest stage reached in a message to us
  std::map<Stage, std::string> sample; // observed text per stage (for payload)
  std::map<Stage, int> sampleSnr;
  std::set<int64_t> heardAt;         // periods where the station transmitted anything
  std::string grid;
};

struct PartnerModel {
  std::map<std::string, StationModel> st;
  // observed messages to us: period -> list
  std::map<int64_t, std::vector<Decode>> toMe;
  int counterfactualDelivered = 0;
  int observedDropped = 0;
};

std::string destOf (std::string const& tx)
{
  auto t = toks (tx);
  if (t.empty ()) return "";
  if (t[0] == "CQ") return "CQ";
  return strip (t[0]);
}

PartnerModel buildModel (Log const& log)
{
  PartnerModel pm;
  auto txTo = [&] (int64_t t, std::string const& call) {
    auto it = log.periods.find (t);
    if (it == log.periods.end ()) return false;
    for (auto const& m : it->second.realTxMsgs) if (destOf (m) == call) return true;
    return false;
  };
  auto txCq = [&] (int64_t t) {
    auto it = log.periods.find (t);
    if (it == log.periods.end ()) return false;
    for (auto const& m : it->second.realTxMsgs) if (destOf (m) == "CQ") return true;
    return false;
  };
  for (auto const& kv : log.periods)
    for (auto const& d : kv.second.rx)
      {
        std::string from = strip (d.in.fromCall);
        if (from.empty () || from == "K5PO") continue;
        auto& s = pm.st[from];
        s.heardAt.insert (kv.first);
        if (!d.in.grid.empty () && s.grid.empty ()) s.grid = d.in.grid;
        if (strip (d.in.toCall) != "K5PO") continue;
        pm.toMe[kv.first].push_back (d);
        Stage sg = stageOfKind (d.in.kind);
        if (sg == StNone) continue;
        s.maxStage = std::max (s.maxStage, static_cast<int> (sg));
        if (!s.sample.count (sg)) { s.sample[sg] = d.in.rawMessage; s.sampleSnr[sg] = d.in.snr; }
      }
  // Hunt: count our grid calls to X on X's TX parity before X first replied.
  for (auto& kv : pm.st)
    {
      std::string const& call = kv.first;
      auto& s = kv.second;
      // find first reply to a hunt call: a report/rreport/roger from X to us
      for (auto const& pk : log.periods)
        {
          int64_t t = pk.first;
          auto tm = pm.toMe.find (t);
          if (tm == pm.toMe.end ()) continue;
          for (auto const& d : tm->second)
            {
              if (strip (d.in.fromCall) != call) continue;
              Stage sg = stageOfKind (d.in.kind);
              if (sg < StReport) continue;
              // count our calls to X in the 3 minutes before t
              int tries = 0;
              for (int64_t u = t - kPeriod; u >= t - 180; u -= 2 * kPeriod)
                if (txTo (u, call)) ++tries;
              if (tries > 0 && !s.calledTries.count (tries)) s.calledTries[tries] = sg;
              break;
            }
          if (!s.calledTries.empty ()) break;
        }
      // Run: X called us (grid or report). Did X continue after our answer?
      for (auto const& pk : log.periods)
        {
          int64_t t = pk.first;
          auto tm = pm.toMe.find (t);
          if (tm == pm.toMe.end ()) continue;
          bool caller = false;
          for (auto const& d : tm->second)
            if (strip (d.in.fromCall) == call && stageOfKind (d.in.kind) >= StGrid && stageOfKind (d.in.kind) <= StReport)
              caller = true;
          if (!caller) continue;
          (void) txCq;
          // our answers in the next periods
          int answers = 0;
          for (int64_t u = t + kPeriod; u <= t + 240; u += 2 * kPeriod)
            {
              if (txTo (u, call)) ++answers;
              auto nx = pm.toMe.find (u + kPeriod);
              if (nx == pm.toMe.end ()) continue;
              for (auto const& d : nx->second)
                {
                  if (strip (d.in.fromCall) != call) continue;
                  Stage sg = stageOfKind (d.in.kind);
                  if (sg >= StRReport && answers > 0)
                    {
                      if (!s.answeredTries.count (answers)) s.answeredTries[answers] = sg;
                    }
                }
              if (!s.answeredTries.empty ()) break;
            }
          if (!s.answeredTries.empty ()) break;
        }
    }
  return pm;
}

// ---- simulation ------------------------------------------------------------

struct Config {
  std::string name;
  int maxQsos = 2;
  bool hunt = true;
  bool answerCallers = false;  // alpha14 "Answer stations calling me"
  bool lateSwap = false;       // alpha14 late-reply waveform swap
  bool wrapUp = false;         // press Wrap Up at window end
  bool counterfactual = true;
  bool guided = false;         // incident replay: follow the real logged picks
  bool slot3WhenNeeded = false; // tweaks: apply weak-partner deferral as in the app
  bool reportComp = false;      // tweaks: balance power by signal reports
};

struct QsoRec { std::string call; int64_t on; int64_t off; };

struct Result {
  std::vector<QsoRec> qsos;
  int txPeriods = 0;
  int wastedTx = 0;
  int cqPeriods = 0;
  double periodsPerQso = 0;
  int callersSeen = 0;
  int callersAnswered = 0;
  int callersIgnored = 0;
  int callersDelayed = 0;
  double callerDelayPeriods = 0;
  int counterfactual = 0;
  int observedDropped = 0;
  int swaps = 0;
  int lvl2 = 0;   // tweaks: TX periods at the 2-stream level (slot 3 only when needed)
  int lvl3 = 0;   // tweaks: TX periods at the 3-stream level
  int lvlOther = 0;
  int lvlOpened = 0, lvlDeferred = 0, lvlSteppedDown = 0;
  std::vector<double> compDb; // per directed stream, weight relative to even, dB
  std::vector<std::string> trace;
  int64_t wrapDoneAt = -1;
};

struct SimTx { std::vector<std::string> msgs; };

double gridKm (std::string const& g)
{
  if (g.size () < 4) return 0;
    double lon1 = ('E' - 'A') * 20 + 2 * 2 + 1.0;
  double lat1 = ('M' - 'A') * 10 + 2 + 0.5;
  char a = std::toupper (static_cast<unsigned char> (g[0])), b = std::toupper (static_cast<unsigned char> (g[1]));
  if (a < 'A' || a > 'R' || b < 'A' || b > 'R') return 0;
  double lon2 = (a - 'A') * 20 + (g[2] - '0') * 2 + 1.0;
  double lat2 = (b - 'A') * 10 + (g[3] - '0') + 0.5;
  double const R = 6371.0, d2r = M_PI / 180.0;
  double dl = (lon2 - lon1) * d2r, dla = (lat2 - lat1) * d2r;
  double h = std::sin (dla / 2) * std::sin (dla / 2) + std::cos (lat1 * d2r) * std::cos (lat2 * d2r) * std::sin (dl / 2) * std::sin (dl / 2);
  return 2 * R * std::asin (std::min (1.0, std::sqrt (h)));
}

} // namespace
namespace {

struct Window {
  std::string name;
  Log const* log;
  int64_t start, end;     // inclusive period starts
  bool hunt;
  int realMax;
};

std::string payloadFor (StationModel const& s, Stage sg, std::string const& call)
{
  auto it = s.sample.find (sg);
  if (it != s.sample.end ())
    {
      auto t = toks (it->second);
      if (t.size () >= 3) return t[2];
      if (sg == StGrid && !s.grid.empty ()) return s.grid;
      return "";
    }
  // fall back to any sample
  for (auto const& kv : s.sample)
    {
      auto t = toks (kv.second);
      if (t.size () >= 3 && (t[2][0] == '-' || t[2][0] == '+') ) return t[2];
      if (t.size () >= 3 && t[2][0] == 'R' && t[2].size () > 1 && (t[2][1] == '-' || t[2][1] == '+')) return t[2].substr (1);
    }
  (void) call;
  return sg == StGrid ? s.grid : "-10";
}

Result run (Window const& w, Config const& cfg, bool trace)
{
  Log const& log = *w.log;
  PartnerModel pm = buildModel (log);
  Slot3LevelSchedule slot3;
  ReportCompensation comp;
  Result res;

  MultiQsoSequencer seq (cfg.maxQsos);
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMaxTries (3);
  seq.setDupeWindowDays (30);
  seq.setMode (cfg.hunt ? SequencerMode::Hunt : SequencerMode::Run);
  {
    auto pc = PriorityConfig::deserialize ("Snr:1,NeededDxcc:1,NeededDxccOnBand:1,Distance:1,NewCall:1,LotwUser:1");
    pc.prioritizeCallers = cfg.answerCallers;
    seq.setPriorityConfig (pc);
  }
  std::vector<std::string> events;
  seq.setEventCallback ([&] (SequencerEventInfo const& e) {
    events.push_back (e.type + " " + e.call + " " + e.reason);
  });

  // our TX parity: parity of real TX periods in the window
  int txParity = -1;
  for (auto const& kv : log.periods)
    if (kv.first >= w.start && kv.first <= w.end && kv.second.realTx) { txParity = parityOf (kv.first); break; }
  if (txParity < 0) txParity = 0;

  // simulated TX history: period -> messages actually put on air
  std::map<int64_t, std::vector<std::string>> simTx;
  // pending TX decided by the RX period before, early and after late pass
  std::vector<std::string> pendingEarly, pendingLate;
  bool haveLate = false;

  // partner bookkeeping
  std::map<std::string, int> huntCalls;     // our grid calls to X since X last replied to us
  std::map<std::string, int> runAnswers;    // our answers to caller X
  std::map<std::string, int64_t> firstCallHeard; // caller -> first period heard calling us
  std::map<std::string, int64_t> answeredAt;
  std::set<std::string> worked;

  auto realTxAt = [&] (int64_t t) {
    auto it = log.periods.find (t);
    return it != log.periods.end () && it->second.realTx;
  };
  auto simTxTo = [&] (int64_t t, std::string const& c) -> std::string {
    auto it = simTx.find (t);
    if (it == simTx.end ()) return "";
    for (auto const& m : it->second) if (destOf (m) == c) return m;
    return "";
  };
  auto simCq = [&] (int64_t t) {
    auto it = simTx.find (t);
    if (it == simTx.end ()) return false;
    for (auto const& m : it->second) if (destOf (m) == "CQ") return true;
    return false;
  };
  auto realTxTo = [&] (int64_t t, std::string const& c) -> std::string {
    auto it = log.periods.find (t);
    if (it == log.periods.end ()) return "";
    for (auto const& m : it->second.realTxMsgs) if (destOf (m) == c) return m;
    return "";
  };
  auto realCq = [&] (int64_t t) {
    auto it = log.periods.find (t);
    if (it == log.periods.end ()) return false;
    for (auto const& m : it->second.realTxMsgs) if (destOf (m) == "CQ") return true;
    return false;
  };

  auto enrich = [&] (DecodedInput& d) {
    if (!d.grid.empty ()) d.distanceKm = gridKm (d.grid);
    d.addressedToMe = strip (d.toCall) == "K5PO";
  };
  // Logbook dupe history, as MainWindow fills logLastWorkedUtcSec from the
  // imported log: latest QSO with this call on this band/mode that ended
  // before the current period.
  auto enrichLog = [&] (DecodedInput& d, int64_t t) {
    enrich (d);
    auto it = log.logbook.find (strip (d.fromCall) + "|" + log.band);
    if (it == log.logbook.end ()) return;
    // Only QSOs logged before this window starts: completions inside the
    // window belong to the real session, and the replay tracks its own.
    for (auto u : it->second) if (u < w.start && u < t && u > d.logLastWorkedUtcSec) d.logLastWorkedUtcSec = u;
  };

  // Build the decode feed for RX period t, split into early/late.
  auto buildFeed = [&] (int64_t t, std::vector<DecodedInput>& early, std::vector<DecodedInput>& late) {
    int64_t prev = t - kPeriod;
    std::set<std::string> present;
    auto pit = log.periods.find (t);
    if (pit != log.periods.end ())
      for (auto const& d : pit->second.rx)
        {
          DecodedInput in = d.in;
          enrichLog (in, t);
          std::string from = strip (in.fromCall);
          if (strip (in.toCall) == "K5PO" && from != "K5PO")
            {
              bool observedReply = !realTxTo (prev, from).empty ();
              bool observedCqAnswer = !observedReply && realCq (prev);
              bool keep;
              if (observedReply) keep = !simTxTo (prev, from).empty ();
              else if (observedCqAnswer) keep = simCq (prev);
              else keep = true;   // unsolicited / tail caller: happened regardless
              if (!keep) { ++res.observedDropped; continue; }
            }
          enrich (in);
          present.insert (from + "|" + in.rawMessage);
          if (d.late) late.push_back (in); else early.push_back (in);
        }
    if (!cfg.counterfactual) return;
    // Counterfactual replies: we transmitted to X at prev, the real station did not
    // get that same transmission then, and X is known to reply to that kind of message.
    auto sit = simTx.find (prev);
    if (sit == simTx.end ()) return;
    for (auto const& m : sit->second)
      {
        std::string x = destOf (m);
        if (x.empty () || x == "CQ") continue;
        bool already = false;
        for (auto const& in : early) if (strip (in.fromCall) == x && strip (in.toCall) == "K5PO") already = true;
        for (auto const& in : late) if (strip (in.fromCall) == x && strip (in.toCall) == "K5PO") already = true;
        if (already) continue;
        // if the real log sent the same kind of message to X at prev, the observed
        // outcome (possibly silence) stands.
        std::string real = realTxTo (prev, x);
        DecodedInput ours, theirs;
        parseFt8Message (m, ours);
        bool sameKind = false;
        if (!real.empty () && parseFt8Message (real, theirs)) sameKind = theirs.kind == ours.kind;
        if (sameKind) continue;
        auto sm = pm.st.find (x);
        if (sm == pm.st.end ()) continue;
        StationModel const& s = sm->second;
        // X must be active: heard within +-60 s
        bool active = false;
        for (int64_t u = t - 60; u <= t + 60; u += kPeriod) if (s.heardAt.count (u)) active = true;
        if (!active) continue;
        Stage reply = StNone;
        if (ours.kind == MessageKind::Grid)
          {
            int n = ++huntCalls[x];
            for (auto const& kv : s.calledTries) if (n >= kv.first) reply = static_cast<Stage> (kv.second);
          }
        else if (ours.kind == MessageKind::Report)
          {
            int n = ++runAnswers[x];
            for (auto const& kv : s.answeredTries) if (n >= kv.first) reply = static_cast<Stage> (kv.second);
            if (reply == StNone && s.maxStage >= StRReport) reply = StRReport;
          }
        else if (ours.kind == MessageKind::RReport)
          {
            if (s.maxStage >= StRoger) reply = StRoger;
          }
        else continue;   // RR73/73: partner's final 73 is optional, not needed
        if (reply == StNone) continue;
        DecodedInput in;
        std::string pl = payloadFor (s, reply, x);
        std::string text = "K5PO " + x + (pl.empty () ? "" : " " + pl);
        if (reply == StRoger) text = "K5PO " + x + " RR73";
        if (reply == StRReport && pl.size () && pl[0] != 'R') text = "K5PO " + x + " R" + pl;
        parseFt8Message (text, in);
        in.snr = s.sampleSnr.count (reply) ? s.sampleSnr.at (reply) : -10;
        in.freqHz = 1500;
        in.periodParity = parityOf (t);
        enrich (in);
        early.push_back (in);
        ++res.counterfactual;
        if (trace) res.trace.push_back (hms (t) + "  ASSUMED reply " + text + " (we sent: " + m + ")");
      }
  };

  auto collectTx = [&] (PeriodResult const& r, int upcomingTxParity) {
    std::vector<std::string> tx;
    int const cap = std::min (seq.effectiveMaxQsos (), 3);
    if (cfg.maxQsos > 1)
      {
        for (auto const& s : r.qsoSlots)
          if (!s.paused && s.txParity == upcomingTxParity && !s.nextTxMessage.empty () && static_cast<int> (tx.size ()) < cap)
            tx.push_back (s.nextTxMessage);
        if (tx.empty () && !r.cqMessage.empty ()) tx.push_back (r.cqMessage);
      }
    return tx;
  };

  // Max QSOs 1 single-QSO model (stock sequencing approximated)
  struct Single {
    std::string call;
    QsoStep step = QsoStep::Empty;
    int txCount = 0;
    bool logged = false;
    bool rogerSent = false;
    int64_t on = 0;
    std::string rptRcvd;
    bool callerAnswer = false; // we answer a caller (run)
  } sg;

  std::map<int64_t, std::set<std::string>> repliesAt;   // RX period -> stations that addressed us
  std::map<std::string, int64_t> qsoStart;
  double qsoPeriodsSum = 0;

  auto noteCompleted = [&] (std::string const& call, int64_t t) {
    QsoRec q; q.call = call; q.off = t;
    auto it = qsoStart.find (call);
    q.on = it == qsoStart.end () ? t : it->second;
    res.qsos.push_back (q);
    qsoPeriodsSum += std::max<int64_t> (1, (q.off - q.on) / kPeriod + 1);
    worked.insert (call);
    // Max QSOs 1: the stock log path tells the sequencer the station was worked.
    if (cfg.maxQsos == 1) seq.noteSessionWorked (call, w.log->band, "FT8", t);
  };

  bool txEnabled = true;
  int lastTxParity = -1;
  int64_t lastT = w.end;
  int extra = 0;
  bool wrapPressed = false;
  for (int64_t t = w.start; t <= lastT; t += kPeriod)
    {
      int const par = parityOf (t);
      // TX parity can change inside a window (operator flips Tx even/odd), so
      // take it from the nearest real TX period instead of fixing it once.
      {
        for (int k = 0; k < 40; ++k)
          {
            bool f = realTxAt (t + k * kPeriod), b = realTxAt (t - k * kPeriod);
            if (f || b) { txParity = (parityOf (t) + k) % 2; break; }
          }
      }
      bool rxPeriod = par != txParity;
      if (realTxAt (t)) rxPeriod = false;
      if (txParity != lastTxParity)
        {
          if (lastTxParity >= 0)
            {
              // Operator flipped the TX cycle: slots from the old cycle cannot
              // continue. Start the sequencer fresh (assumed operator reset).
              seq.clearActiveForQsy (t, w.log->band, "FT8");
              seq.clearSingle ();
              sg = Single {};
              if (trace) res.trace.push_back (hms (t) + " TX cycle flipped: slots cleared (assumed)");
            }
          lastTxParity = txParity;
        }
      if (rxPeriod)
        {
          std::vector<DecodedInput> early, late;
          buildFeed (t, early, late);
          for (auto* v : {&early, &late})
            for (auto const& d : *v)
              if (strip (d.toCall) == "K5PO") repliesAt[t].insert (strip (d.fromCall));
          for (auto* v : {&early, &late})
            for (auto const& d : *v) comp.noteDecode (d, "K5PO");
          // caller accounting
          for (auto* v : {&early, &late})
            for (auto const& d : *v)
              if (strip (d.toCall) == "K5PO")
                {
                  std::string f = strip (d.fromCall);
                  Stage s = stageOfKind (d.kind);
                  if ((s == StGrid || s == StReport) && !firstCallHeard.count (f) && !worked.count (f))
                    firstCallHeard[f] = t;
                }
          int const upcoming = txParity;
          if (cfg.maxQsos > 1)
            {
              auto r = seq.processPeriod (early, par, t + kPeriod - 2, w.log->band, "FT8");
              for (auto const& q : r.completed) noteCompleted (q.call, t);
              pendingEarly = collectTx (r, upcoming);
              pendingLate = pendingEarly;
              haveLate = false;
              if (!late.empty ())
                {
                  auto r2 = seq.processLateDecode (late, par, t + kPeriod + 1, w.log->band, "FT8");
                  for (auto const& q : r2.completed) noteCompleted (q.call, t);
                  pendingLate = collectTx (r2, upcoming);
                  haveLate = true;
                }
              for (auto const& s : seq.qsoSlots ())
                if (!s.isEmpty () && !qsoStart.count (s.call)) qsoStart[s.call] = t;
              if (cfg.guided)
                {
                  // Make the slots follow the real logged picks for the coming TX
                  // period: drop automatic picks the real station did not call,
                  // then add the real picks (manualAdd entry point).
                  auto nx = log.periods.find (t + kPeriod);
                  if (nx != log.periods.end () && nx->second.realTx)
                    {
                      std::set<std::string> want;
                      for (auto const& m : nx->second.realTxMsgs)
                        {
                          std::string x = destOf (m);
                          if (x != "CQ" && !x.empty ()) want.insert (x);
                        }
                      // keep slots already in progress with a partner reply
                      for (size_t i = 0; i < seq.qsoSlots ().size (); ++i)
                        {
                          auto const& s = seq.qsoSlots ()[i];
                          if (s.isEmpty () || s.step == QsoStep::Logged) continue;
                          if (!want.count (strip (s.call)) && !s.partnerReplied && s.step == QsoStep::Grid)
                            {
                              if (trace) res.trace.push_back (hms (t) + "  GUIDED drop " + s.call);
                              seq.dropSlot (int (i));
                            }
                        }
                      for (auto const& x : want)
                        {
                          bool active = false;
                          int empty = 0;
                          for (auto const& s : seq.qsoSlots ())
                            {
                              if (!s.isEmpty () && strip (s.call) == x) active = true;
                              if (s.isEmpty () || s.step == QsoStep::Logged) ++empty;
                            }
                          if (active) continue;
                          // With "Answer stations calling me" on, a caller that
                          // took a slot keeps it; the real pick is not forced in.
                          if (cfg.answerCallers && empty == 0) continue;
                          DecodedInput d;
                          d.fromCall = x; d.toCall = "CQ"; d.kind = MessageKind::CQ; d.snr = -10;
                          auto pit = log.periods.find (t);
                          if (pit != log.periods.end ())
                            for (auto const& dd : pit->second.rx)
                              if (strip (dd.in.fromCall) == x) { d = dd.in; if (d.kind != MessageKind::CQ && strip (d.toCall) != "K5PO") { d.kind = MessageKind::CQ; } break; }
                          enrich (d);
                          auto mr = seq.manualAdd (d, par, t + kPeriod - 2, w.log->band, "FT8", -1, true);
                          if (trace) res.trace.push_back (hms (t) + "  GUIDED manual add " + x + " status " + std::to_string (int (mr.status)));
                        }
                      // recompute pending TX from current slots, keeping the
                      // early/late distinction: messages decided by the late pass
                      // only reach the air when the late swap is on.
                      PeriodResult rr; rr.qsoSlots = seq.qsoSlots ();
                      auto now = collectTx (rr, upcoming);
                      if (!haveLate) { pendingEarly = now; pendingLate = now; }
                      else
                        {
                          pendingLate = now;
                          std::vector<std::string> e;
                          for (auto const& m : pendingEarly)
                            {
                              std::string x = destOf (m);
                              bool still = false;
                              for (auto const& s : seq.qsoSlots ()) if (!s.isEmpty () && strip (s.call) == x) still = true;
                              if (still) e.push_back (m);
                            }
                          for (auto const& m : now)
                            {
                              std::string x = destOf (m);
                              bool had = false;
                              for (auto const& q : e) if (destOf (q) == x) had = true;
                              bool wasEarly = false;
                              for (auto const& q : pendingEarly) if (destOf (q) == x) wasEarly = true;
                              if (!had && !wasEarly) e.push_back (m);
                            }
                          pendingEarly = e;
                        }
                    }
                }
            }
          else
            {
              // single: feed partner replies into our model, then let processSingle pick.
              std::vector<DecodedInput> all = early;
              all.insert (all.end (), late.begin (), late.end ());
              if (!sg.call.empty () && !sg.logged)
                {
                  for (auto const& d : all)
                    {
                      if (strip (d.fromCall) != sg.call || strip (d.toCall) != "K5PO") continue;
                      if (d.kind == MessageKind::Report && (sg.step == QsoStep::Grid || sg.step == QsoStep::Report))
                        { sg.step = QsoStep::RReport; sg.txCount = 0; sg.rptRcvd = d.report; }
                      else if (d.kind == MessageKind::RReport)
                        { sg.step = QsoStep::RR73; sg.txCount = 0; sg.rptRcvd = d.report; }
                      else if ((d.kind == MessageKind::RR73 || d.kind == MessageKind::RRR) && (sg.step == QsoStep::RReport || sg.step == QsoStep::RR73))
                        { sg.step = QsoStep::Logged; sg.logged = true; noteCompleted (sg.call, t); }
                      else if (d.kind == MessageKind::SeventyThree && sg.step == QsoStep::RR73)
                        { sg.step = QsoStep::Logged; sg.logged = true; noteCompleted (sg.call, t); }
                    }
                }
              if (sg.logged && sg.rogerSent) { sg = Single {}; }
              SingleQsoState st;
              st.call = sg.logged ? "" : sg.call;
              st.step = sg.step;
              if (sg.logged) sg = Single {};
              auto dec = seq.processSingle (all, st, par, t + kPeriod - 2, w.log->band, "FT8");
              if (dec.action == SingleAction::Drop) sg = Single {};
              if ((dec.action == SingleAction::Pick || dec.action == SingleAction::Bump) && dec.decodeIndex >= 0)
                {
                  auto const& d = all[static_cast<size_t> (dec.decodeIndex)];
                  sg = Single {};
                  sg.call = strip (d.fromCall);
                  sg.on = t;
                  qsoStart[sg.call] = t;
                  if (cfg.hunt) sg.step = QsoStep::Grid;
                  else if (d.kind == MessageKind::Report) { sg.step = QsoStep::RReport; sg.rptRcvd = d.report; }
                  else if (d.kind == MessageKind::RReport) sg.step = QsoStep::RR73;
                  else sg.step = QsoStep::Report;
                }
              pendingEarly.clear ();
              if (!sg.call.empty ())
                {
                  std::string m;
                  switch (sg.step)
                    {
                    case QsoStep::Grid: m = sg.call + " K5PO EM26"; break;
                    case QsoStep::Report: m = sg.call + " K5PO -10"; break;
                    case QsoStep::RReport: m = sg.call + " K5PO R-10"; break;
                    case QsoStep::RR73: m = sg.call + " K5PO RR73"; break;
                    default: break;
                    }
                  if (!m.empty ()) pendingEarly.push_back (m);
                }
              else if (!cfg.hunt && !seq.wrapUpActive ()) pendingEarly.push_back ("CQ K5PO EM26");
              pendingLate = pendingEarly;
              haveLate = false;
            }
          if (trace)
            {
              std::string s = hms (t) + " RX";
              for (auto const& d : early) if (strip (d.toCall) == "K5PO") s += " [" + d.rawMessage + "]";
              for (auto const& d : late) if (strip (d.toCall) == "K5PO") s += " [late " + d.rawMessage + "]";
              s += " -> next TX:";
              for (auto const& m : pendingEarly) s += " " + m + ";";
              if (haveLate && pendingLate != pendingEarly) { s += " late-pass:"; for (auto const& m : pendingLate) s += " " + m + ";"; }
              for (auto const& e : events) s += " {" + e + "}";
              res.trace.push_back (s);
            }
          events.clear ();
        }
      else
        {
          // our TX period
          if (t > w.end && !wrapPressed) break;
          // TX is held off only inside a real pause: no logged TX for more
          // than 60 s around this period. Isolated missing TX lines still count.
          bool enabled = true;
          if (t <= w.end && !realTxAt (t))
            {
              bool near = false;
              for (int k = 1; k <= 4; ++k) if (realTxAt (t - k * kPeriod) || realTxAt (t + k * kPeriod)) near = true;
              enabled = near;
            }
          std::vector<std::string> air;
          if (enabled)
            {
              air = pendingEarly;
              if (haveLate && cfg.lateSwap && pendingLate != pendingEarly) { air = pendingLate; ++res.swaps; }
            }
          simTx[t] = air;
          int levelDivisor = 0;
          bool levelDecision = false;
          if (cfg.maxQsos == 3 && enabled && !pendingEarly.empty ())
            {
              // Level is decided from the waveform built at the start of our
              // TX period. Only actual TX periods advance the hysteresis.
              std::vector<std::string> initial = pendingEarly;
              if (cfg.slot3WhenNeeded)
                {
                  int const removed = slot3.prepare (true, 3, initial, seq.qsoSlots (), seq.maxTries ());
                  if (removed >= 0)
                    {
                      std::string const held = normalizeCall (slot3.deferredCall ());
                      bool const lateSwap = haveLate && cfg.lateSwap && pendingLate != pendingEarly;
                      if (lateSwap)
                        {
                          // The app skips a late swap that would send the deferred station.
                          for (auto const& m : air)
                            if (normalizeCall (destOf (m)) == held)
                              {
                                air = initial;
                                --res.swaps;
                                break;
                              }
                        }
                      else air = initial;
                    }
                  levelDivisor = slot3.divisor ();
                }
              else
                {
                  levelDivisor = slot3.decideAtPeriodStart (true, 3, static_cast<int> (initial.size ()));
                }
              levelDecision = true;

              // Match the app: a late swap cannot add a third stream to a
              // period that started at the 2-stream level.
              if (cfg.slot3WhenNeeded && levelDivisor == 2 && air.size () > 2)
                {
                  air = initial;
                  --res.swaps;
                }
              simTx[t] = air;
            }
          if (levelDecision)
            {
              if (levelDivisor == 2) ++res.lvl2; else if (levelDivisor == 3) ++res.lvl3; else ++res.lvlOther;
              if (slot3.reason () == "opened") ++res.lvlOpened;
              else if (slot3.reason () == "deferred-weak-partner") ++res.lvlDeferred;
              else if (slot3.reason () == "stepped-down") ++res.lvlSteppedDown;
              if (trace && !slot3.reason ().empty ())
                res.trace.push_back (hms (t) + "  slot3-level " + slot3.reason () + ": " + slot3.detail ());
            }
          if (cfg.maxQsos >= 2 && enabled && !air.empty ())
            {
              std::vector<int> slots;
              auto decision = comp.decide (cfg.reportComp, pendingEarly.empty () ? air : pendingEarly, slots);
              auto scales = decision.scale;
              auto sent = pendingEarly.empty () ? air : pendingEarly;
              if (air != sent)
                {
                  scales = comp.weightsForLateSwap (air, slots);
                  sent = air;
                }
              comp.noteTransmitted (sent, scales);
              for (std::size_t i = 0; i < sent.size () && i < scales.size (); ++i)
                {
                  if (destOf (sent[i]) == "CQ") continue;
                  res.compDb.push_back (scales[i] > 0.0 ? 20.0 * std::log10 (scales[i]) : 0.0);
                }
            }
          if (!air.empty ())
            {
              ++res.txPeriods;
              bool anyCq = false, anyDirected = false;
              for (auto const& m : air)
                {
                  if (destOf (m) == "CQ") anyCq = true; else anyDirected = true;
                  if (cfg.maxQsos > 1) seq.noteMultiTransmission (m, 0);
                  else if (!sg.call.empty ())
                    {
                      seq.noteSingleTransmission (sg.call);
                      ++sg.txCount;
                      if (destOf (m) == sg.call && m.find ("RR73") != std::string::npos)
                        {
                          sg.rogerSent = true;
                          if (!sg.rptRcvd.empty () && !sg.logged && sg.step == QsoStep::RR73)
                            { sg.logged = true; noteCompleted (sg.call, t); }
                        }
                    }
                  std::string x = destOf (m);
                  if (firstCallHeard.count (x) && !answeredAt.count (x)) answeredAt[x] = t;
                }
              if (anyCq && !anyDirected) ++res.cqPeriods;
              // wasted: directed TX with no reply from any addressed station next period
              if (anyDirected)
                {
                  // evaluated later
                }
            }
          if (cfg.maxQsos == 1 && !sg.call.empty () && !sg.logged && sg.txCount > 3)
            {
              sg = Single {};
              seq.clearSingle ();
            }
          if (trace)
            {
              std::string s = hms (t) + " TX";
              if (!enabled) s += " (no real TX this period: TX held off)";
              for (auto const& m : air) s += " " + m + ";";
              res.trace.push_back (s);
            }
          pendingEarly.clear (); pendingLate.clear (); haveLate = false;
        }

      if (cfg.wrapUp && !wrapPressed && t >= w.end - kPeriod && rxPeriod == false)
        {
          seq.activateWrapUp (cfg.maxQsos == 1);
          wrapPressed = true;
          lastT = w.end + 12 * kPeriod;
          if (trace) res.trace.push_back (hms (t) + " Wrap Up pressed");
        }
      if (wrapPressed && !seq.wrapUpActive () && t > w.end)
        {
          res.wrapDoneAt = t;
          break;
        }
      (void) extra;
    }

  // wasted TX periods: a TX period with at least one directed message where
  // none of the addressed stations sent us anything in the next RX period.
  // CQ-only periods are counted separately (cqPeriods).
  res.wastedTx = 0;
  for (auto const& kv : simTx)
    {
      std::set<std::string> dests;
      for (auto const& m : kv.second) if (destOf (m) != "CQ") dests.insert (destOf (m));
      if (dests.empty ()) continue;
      bool replied = false;
      auto it = repliesAt.find (kv.first + kPeriod);
      if (it != repliesAt.end ()) for (auto const& x : dests) if (it->second.count (x)) replied = true;
      if (!replied) ++res.wastedTx;
    }

  for (auto const& kv : firstCallHeard)
    {
      ++res.callersSeen;
      auto a = answeredAt.find (kv.first);
      if (a == answeredAt.end ()) { ++res.callersIgnored; continue; }
      ++res.callersAnswered;
      double delay = (a->second - kv.second) / double (kPeriod) - 1;
      if (delay > 0.5) { ++res.callersDelayed; res.callerDelayPeriods += delay; }
    }
  if (!res.qsos.empty ()) res.periodsPerQso = qsoPeriodsSum / res.qsos.size ();
  (void) txEnabled;
  return res;
}

} // namespace
namespace {

int64_t dayStamp (std::string const& yymmdd, std::string const& hhmmss)
{
  return stampSec (yymmdd + "_" + hhmmss);
}

struct Row { std::string window; Config cfg; Result r; double hours; };

void printRow (Row const& row)
{
  auto const& r = row.r;
  std::printf ("| %s | %s | %d | %.2f | %.1f | %d | %d | %.1f | %d / %d / %d | %d |\n",
    row.window.c_str (), row.cfg.name.c_str (), row.cfg.maxQsos, row.hours,
    r.qsos.size () / row.hours, static_cast<int> (r.qsos.size ()),
    r.wastedTx, r.periodsPerQso, r.callersSeen, r.callersIgnored, r.callersDelayed,
    r.counterfactual);
}

} // namespace

int main (int argc, char** argv)
{
  std::string dir = argc > 1 ? argv[1] : "/workspace/kiwi-imd/logcheck";
  bool trace = false;
  bool reportCompTable = false;
  std::string only;
  for (int i = 2; i < argc; ++i)
    {
      std::string a = argv[i];
      if (a == "--trace") trace = true;
      else if (a.rfind ("--window=", 0) == 0) only = a.substr (9);
      else if (a == "--report-comp") reportCompTable = true;
    }
  Log m20 = loadLogs ({dir + "/20m/ALL_tail.txt", dir + "/20m/ALL_tail2.txt"}, "14.074", "FT8");
  m20.band = "20m";
  Log m80 = loadLogs ({dir + "/ALL.TXT", dir + "/20m/ALL_tail.txt"}, "3.573", "FT8");
  m80.band = "80m";
  loadLogbook (m20, m80, dir + "/wsjtx.log");
  loadEvents (m20, m80, dir + "/20m/events_20261230.jsonl");
  loadEvents (m20, m80, dir + "/20m/events2.jsonl");

  std::vector<Window> windows = {
    {"20m hunt 14:28:30-14:47:45", &m20, dayStamp ("261230", "142830"), dayStamp ("261230", "144745"), true, 2},
    {"20m run 14:48:00-14:51:30", &m20, dayStamp ("261230", "144800"), dayStamp ("261230", "145130"), false, 3},
    {"80m hunt 04:59:00-05:13:15", &m80, dayStamp ("261230", "045900"), dayStamp ("261230", "051315"), true, 2},
    {"80m run 05:13:30-05:38:45", &m80, dayStamp ("261230", "051330"), dayStamp ("261230", "053845"), false, 2},
    {"80m hunt 05:51:15-06:03:00", &m80, dayStamp ("261230", "055115"), dayStamp ("261230", "060300"), true, 2},
    {"80m hunt 13:34:00-13:48:45", &m80, dayStamp ("261230", "133400"), dayStamp ("261230", "134845"), true, 2},
    {"80m run 13:48:45-14:28:15", &m80, dayStamp ("261230", "134845"), dayStamp ("261230", "142815"), false, 2},
  };

  std::vector<std::string> qsoLists;
  std::vector<Config> cfgs;
  auto add = [&] (std::string n, int mq, bool callers, bool swap, bool wrap) {
    Config c; c.name = n; c.maxQsos = mq; c.answerCallers = callers; c.lateSwap = swap; c.wrapUp = wrap;
    cfgs.push_back (c);
  };
  add ("a) alpha13 (callers off, late swap off)", 2, false, false, false);
  add ("b) answer callers on", 2, true, false, false);
  add ("c1) late swap off (callers on)", 2, true, false, false);
  add ("c2) late swap on (alpha14)", 2, true, true, false);
  add ("d1) Max QSOs 1", 1, true, true, false);
  add ("d2) Max QSOs 2", 2, true, true, false);
  add ("d3) Max QSOs 3", 3, true, true, false);
  add ("d4) Max QSOs 3 (slot 3 only when needed)", 3, true, true, false);
  cfgs.back ().slot3WhenNeeded = true;
  add ("e) alpha14 + Wrap Up at end", 2, true, true, true);

  std::printf ("| window | scenario | Max QSOs | hours | QSOs/h | QSOs | wasted TX periods | avg periods/QSO | callers seen/ignored/delayed | assumed replies |\n");
  std::printf ("|---|---|---|---|---|---|---|---|---|---|\n");
  for (auto const& w : windows)
    {
      if (!only.empty () && w.name.find (only) == std::string::npos) continue;
      for (auto c : cfgs)
        {
          c.hunt = w.hunt;
          Result r = run (w, c, trace);
          double hours = (w.end - w.start + kPeriod) / 3600.0;
          printRow ({w.name, c, r, hours});
          std::string q;
          for (auto const& x : r.qsos) q += " " + x.call + "@" + hms (x.off);
          qsoLists.push_back (w.name + " | " + c.name + " |" + q
            + (c.wrapUp ? " | wrap-up done " + (r.wrapDoneAt > 0 ? hms (r.wrapDoneAt) : std::string ("not within 3 min")) : std::string ())
            + " | CQ-only TX periods " + std::to_string (r.cqPeriods)
            + " | late swaps " + std::to_string (r.swaps)
            + (c.maxQsos == 3 ? " | slot3-when-needed TX periods at 2-stream level " + std::to_string (r.lvl2)
               + ", at 3-stream level " + std::to_string (r.lvl3)
               + " | opened " + std::to_string (r.lvlOpened)
               + ", deferred-weak-partner " + std::to_string (r.lvlDeferred)
               + ", stepped-down " + std::to_string (r.lvlSteppedDown) : std::string ()));
          if (trace)
            {
              std::printf ("\nTRACE %s / %s\n", w.name.c_str (), c.name.c_str ());
              for (auto const& l : r.trace) std::printf ("%s\n", l.c_str ());
              std::printf ("QSOs:");
              for (auto const& q : r.qsos) std::printf (" %s@%s", q.call.c_str (), hms (q.off).c_str ());
              std::printf ("\n\n");
            }
        }
    }
  if (reportCompTable)
    {
      std::printf ("\nREPORT COMPENSATION (replay cannot model SNR gains; weights only)\n");
      std::printf ("| window | Max | compensation | directed streams | even | boosted | reduced | min dB | max dB | mean dB |\n");
      std::printf ("|---|---|---|---|---|---|---|---|---|---|\n");
      for (auto const& w : windows)
        {
          if (!only.empty () && w.name.find (only) == std::string::npos) continue;
          for (int mq : {2, 3})
            for (int on : {0, 1})
              {
                Config c;
                c.name = on ? "compensation on" : "compensation off";
                c.maxQsos = mq;
                c.answerCallers = true;
                c.lateSwap = true;
                c.hunt = w.hunt;
                c.reportComp = on != 0;
                Result r = run (w, c, false);
                int even = 0, boosted = 0, reduced = 0;
                double mn = 0, mx = 0, sum = 0;
                for (std::size_t i = 0; i < r.compDb.size (); ++i)
                  {
                    double v = r.compDb[i];
                    if (i == 0 || v < mn) mn = v;
                    if (i == 0 || v > mx) mx = v;
                    sum += v;
                    if (v > 0.05) ++boosted;
                    else if (v < -0.05) ++reduced;
                    else ++even;
                  }
                double mean = r.compDb.empty () ? 0.0 : sum / static_cast<double> (r.compDb.size ());
                std::printf ("| %s | %d | %s | %d | %d | %d | %d | %+.2f | %+.2f | %+.2f |\n",
                  w.name.c_str (), mq, on ? "on" : "off", static_cast<int> (r.compDb.size ()),
                  even, boosted, reduced, mn, mx, mean);
              }
          for (int on : {0, 1})
            {
              Config c;
              c.name = on ? "compensation on" : "compensation off";
              c.maxQsos = 3;
              c.answerCallers = true;
              c.lateSwap = true;
              c.hunt = w.hunt;
              c.slot3WhenNeeded = true;
              c.reportComp = on != 0;
              Result r = run (w, c, false);
              int even = 0, boosted = 0, reduced = 0;
              double mn = 0, mx = 0, sum = 0;
              for (std::size_t i = 0; i < r.compDb.size (); ++i)
                {
                  double v = r.compDb[i];
                  if (i == 0 || v < mn) mn = v;
                  if (i == 0 || v > mx) mx = v;
                  sum += v;
                  if (v > 0.05) ++boosted;
                  else if (v < -0.05) ++reduced;
                  else ++even;
                }
              double mean = r.compDb.empty () ? 0.0 : sum / static_cast<double> (r.compDb.size ());
              std::printf ("| %s | 3 slot3-on-demand | %s | %d | %d | %d | %d | %+.2f | %+.2f | %+.2f |\n",
                w.name.c_str (), on ? "on" : "off", static_cast<int> (r.compDb.size ()),
                even, boosted, reduced, mn, mx, mean);
            }
        }
    }

  std::printf ("\nQSO LISTS\n");
  for (auto const& l : qsoLists) std::printf ("%s\n", l.c_str ());

  // Incident replays on 20 m, guided by the real logged picks.
  Window inc {"20m incidents 14:29:00-14:40:00", &m20, dayStamp ("261230", "142900"), dayStamp ("261230", "144000"), true, 2};
  std::printf ("\nINCIDENTS (guided by real picks)\n");
  struct IC { std::string n; bool callers; bool swap; };
  for (auto ic : {IC {"alpha13: callers off, late swap off", false, false},
                  IC {"callers on, late swap off", true, false},
                  IC {"callers off, late swap on", false, true},
                  IC {"alpha14: callers on, late swap on", true, true}})
    {
      Config c; c.name = ic.n; c.maxQsos = 2; c.hunt = true; c.answerCallers = ic.callers; c.lateSwap = ic.swap; c.guided = true;
      Result r = run (inc, c, true);
      std::printf ("\n== %s: QSOs %d\n", ic.n.c_str (), int (r.qsos.size ()));
      for (auto const& l : r.trace)
        if (l.substr (0, 8) >= "14:35:00" && l.substr (0, 8) <= "14:38:30") std::printf ("%s\n", l.c_str ());
    }
  return 0;
}
