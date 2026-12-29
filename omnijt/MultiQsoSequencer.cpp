// JTverse, GPL-3, derived from WSJT-X/WSJT-Z

#include "MultiQsoSequencer.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace omnijt {

namespace {

std::string toUpper (std::string s)
{
  for (auto& ch : s) ch = static_cast<char> (std::toupper (static_cast<unsigned char> (ch)));
  return s;
}

std::vector<std::string> splitTokens (std::string const& s)
{
  std::vector<std::string> out;
  std::istringstream iss (s);
  std::string tok;
  while (iss >> tok) out.push_back (toUpper (tok));
  return out;
}

bool isMaidenhead4 (std::string const& tok)
{
  if (tok.size () != 4) return false;
  if (tok == "RR73") return false;
  return tok[0] >= 'A' && tok[0] <= 'R'
      && tok[1] >= 'A' && tok[1] <= 'R'
      && std::isdigit (static_cast<unsigned char> (tok[2]))
      && std::isdigit (static_cast<unsigned char> (tok[3]));
}

bool isSignedReport (std::string const& tok)
{
  if (tok.size () < 2 || tok.size () > 4) return false;
  if (tok[0] != '+' && tok[0] != '-') return false;
  for (size_t i = 1; i < tok.size (); ++i)
    {
      if (!std::isdigit (static_cast<unsigned char> (tok[i]))) return false;
    }
  return true;
}

bool isRReport (std::string const& tok)
{
  return tok.size () >= 3 && tok[0] == 'R' && isSignedReport (tok.substr (1));
}

bool looksLikeCallsign (std::string const& raw)
{
  std::string s = raw;
  if (s.size () >= 2 && s.front () == '<' && s.back () == '>')
    {
      s = s.substr (1, s.size () - 2);
    }
  if (s.size () < 3 || s.size () > 13) return false;
  bool hasDigit = false;
  bool hasAlpha = false;
  for (char c : s)
    {
      if (std::isdigit (static_cast<unsigned char> (c))) hasDigit = true;
      else if (std::isalpha (static_cast<unsigned char> (c))) hasAlpha = true;
      else if (c != '/') return false;
    }
  return hasDigit && hasAlpha;
}

bool isContinentCode (std::string const& t)
{
  return t == "NA" || t == "EU" || t == "AS" || t == "AF"
      || t == "OC" || t == "SA" || t == "AN";
}

bool isActivityTag (std::string const& t)
{
  return t == "POTA" || t == "SOTA" || t == "TEST" || t == "FD"
      || t == "WW" || t == "IOTA" || t == "QRP" || t == "WWFF"
      || t == "COTA" || t == "BOTA" || t == "VOTA" || t == "SKCC";
}

std::string ruleToName (PriorityRule r)
{
  switch (r)
    {
    case PriorityRule::NeededDxcc: return "NeededDxcc";
    case PriorityRule::NeededDxccOnBand: return "NeededDxccOnBand";
    case PriorityRule::NewCall: return "NewCall";
    case PriorityRule::Distance: return "Distance";
    case PriorityRule::Snr: return "Snr";
    }
  return "Snr";
}

bool nameToRule (std::string const& name, PriorityRule& out)
{
  if (name == "NeededDxcc") { out = PriorityRule::NeededDxcc; return true; }
  if (name == "NeededDxccOnBand") { out = PriorityRule::NeededDxccOnBand; return true; }
  if (name == "NewCall") { out = PriorityRule::NewCall; return true; }
  if (name == "Distance") { out = PriorityRule::Distance; return true; }
  if (name == "Snr") { out = PriorityRule::Snr; return true; }
  return false;
}

} // namespace

char const * qsoStepName (QsoStep step)
{
  switch (step)
    {
    case QsoStep::Empty: return "Waiting";
    case QsoStep::Grid: return "Grid";
    case QsoStep::Report: return "Report";
    case QsoStep::RReport: return "R-Report";
    case QsoStep::RR73: return "RR73";
    case QsoStep::Logged: return "Logged";
    }
  return "Waiting";
}

PriorityConfig PriorityConfig::defaults ()
{
  PriorityConfig cfg;
  cfg.alwaysPrioritizeNeededDxcc = true;
  cfg.rules = {
    {PriorityRule::NeededDxcc, true},
    {PriorityRule::NeededDxccOnBand, true},
    {PriorityRule::NewCall, true},
    {PriorityRule::Distance, true},
    {PriorityRule::Snr, true},
  };
  return cfg;
}

std::string PriorityConfig::serialize () const
{
  std::ostringstream oss;
  for (size_t i = 0; i < rules.size (); ++i)
    {
      if (i > 0) oss << ',';
      oss << ruleToName (rules[i].rule) << ':' << (rules[i].enabled ? '1' : '0');
    }
  return oss.str ();
}

PriorityConfig PriorityConfig::deserialize (std::string const& s)
{
  if (s.empty ()) return defaults ();
  PriorityConfig cfg;
  cfg.alwaysPrioritizeNeededDxcc = true;
  std::istringstream iss (s);
  std::string item;
  while (std::getline (iss, item, ','))
    {
      auto pos = item.find (':');
      std::string name = (pos == std::string::npos) ? item : item.substr (0, pos);
      bool enabled = (pos == std::string::npos) ? true : (item.substr (pos + 1) != "0");
      PriorityRule rule;
      if (nameToRule (name, rule))
        {
          cfg.rules.push_back ({rule, enabled});
        }
    }
  if (cfg.rules.empty ()) return defaults ();
  return cfg;
}

std::string CompletedQso::dedupeKey () const
{
  return toUpper (call) + "|" + toUpper (band) + "|" + toUpper (mode);
}

std::string formatSnrReport (int snr)
{
  int clamped = std::max (-50, std::min (50, snr));
  char buf[8];
  if (clamped >= 0)
    {
      std::snprintf (buf, sizeof (buf), "+%02d", clamped);
    }
  else
    {
      std::snprintf (buf, sizeof (buf), "-%02d", -clamped);
    }
  return std::string (buf);
}

bool parseFt8Message (std::string const& messageText, DecodedInput& out)
{
  out.rawMessage = messageText;
  out.toCall.clear ();
  out.directedTarget.clear ();
  out.fromCall.clear ();
  out.grid.clear ();
  out.report.clear ();
  out.kind = MessageKind::Unknown;

  auto tokens = splitTokens (messageText);
  if (tokens.size () < 2) return false;

  auto cleanCall = [] (std::string const& t) {
    if (t.size () >= 2 && t.front () == '<' && t.back () == '>')
      return t.substr (1, t.size () - 2);
    return t;
  };

  if (tokens[0] == "CQ")
    {
      out.toCall = "CQ";
      out.kind = MessageKind::CQ;
      if (tokens.size () >= 3 && !looksLikeCallsign (tokens[1]) && looksLikeCallsign (tokens[2]))
        {
          out.directedTarget = tokens[1];
          out.fromCall = cleanCall (tokens[2]);
          if (tokens.size () >= 4 && isMaidenhead4 (tokens[3]))
            {
              out.grid = tokens[3];
            }
        }
      else if (looksLikeCallsign (tokens[1]))
        {
          out.fromCall = cleanCall (tokens[1]);
          if (tokens.size () >= 3 && isMaidenhead4 (tokens[2]))
            {
              out.grid = tokens[2];
            }
        }
      else
        {
          out.kind = MessageKind::Unknown;
          return false;
        }
      return true;
    }

  if (!looksLikeCallsign (tokens[0]) || !looksLikeCallsign (tokens[1]))
    {
      return false;
    }

  out.toCall = cleanCall (tokens[0]);
  out.fromCall = cleanCall (tokens[1]);

  if (tokens.size () == 2)
    {
      out.kind = MessageKind::Grid; // caller without grid
      return true;
    }

  std::string const& third = tokens[2];
  if (third == "RR73")
    {
      out.kind = MessageKind::RR73;
      out.report = "RR73";
    }
  else if (third == "RRR")
    {
      out.kind = MessageKind::RRR;
      out.report = "RRR";
    }
  else if (third == "73")
    {
      out.kind = MessageKind::SeventyThree;
      out.report = "73";
    }
  else if (isRReport (third))
    {
      out.kind = MessageKind::RReport;
      out.report = third.substr (1);
    }
  else if (isSignedReport (third))
    {
      out.kind = MessageKind::Report;
      out.report = third;
    }
  else if (isMaidenhead4 (third))
    {
      out.kind = MessageKind::Grid;
      out.grid = third;
    }
  else
    {
      out.kind = MessageKind::Unknown;
      return false;
    }
  return true;
}

bool isDirectedCqAllowed (std::string const& directedTarget,
                          std::string const& myContinent,
                          std::string const& myCountry,
                          std::string const& callerContinent)
{
  std::string target = toUpper (directedTarget);
  if (target.empty ()) return true;

  std::string myCont = toUpper (myContinent);
  std::string callerCont = toUpper (callerContinent);
  std::string myCty = toUpper (myCountry);

  if (isActivityTag (target)) return true;

  if (target == "DX")
    {
      if (!myCont.empty () && !callerCont.empty () && callerCont != "UN")
        {
          return callerCont != myCont;
        }
      return true;
    }

  if (isContinentCode (target))
    {
      return !myCont.empty () && myCont == target;
    }

  if (target == "US" || target == "USA" || target == "K" || target == "W")
    {
      return myCty.find ("UNITED STATES") != std::string::npos;
    }

  // Known non-US country/region directed CQs (e.g. CQ JA, CQ VK, CQ DL, CQ UK)
  // If we are in the US/NA, reject unrecognized 2-4 letter geographic targets
  // unless they match our country or continent.
  if (target.size () >= 2 && target.size () <= 4)
    {
      // Two-letter US state codes (e.g. CQ AR) are rare; if target isn't our
      // continent/activity/US, treat as an excluded directed CQ.
      return false;
    }

  return true;
}

MultiQsoSequencer::MultiQsoSequencer (int maxQsos)
{
  setMaxQsos (maxQsos);
}

void MultiQsoSequencer::setMyStation (std::string const& myCall,
                                      std::string const& myGrid,
                                      std::string const& myContinent,
                                      std::string const& myCountry)
{
  myCall_ = upperTrim (myCall);
  myGrid_ = upperTrim (myGrid);
  if (myGrid_.size () > 4) myGrid_ = myGrid_.substr (0, 4);
  myContinent_ = upperTrim (myContinent);
  myCountry_ = myCountry;
}

void MultiQsoSequencer::setMaxQsos (int maxQsos)
{
  maxQsos_ = std::max (1, std::min (3, maxQsos));
  slots_.resize (static_cast<size_t> (maxQsos_));
  for (int i = 0; i < maxQsos_; ++i)
    {
      slots_[static_cast<size_t> (i)].index = i;
    }
}

void MultiQsoSequencer::setMaxTries (int maxTries)
{
  maxTries_ = std::max (1, maxTries);
}

void MultiQsoSequencer::reset ()
{
  for (int i = 0; i < maxQsos_; ++i)
    {
      QsoSlot empty;
      empty.index = i;
      slots_[static_cast<size_t> (i)] = empty;
    }
}

std::string MultiQsoSequencer::upperTrim (std::string const& s)
{
  size_t b = 0;
  while (b < s.size () && std::isspace (static_cast<unsigned char> (s[b]))) ++b;
  size_t e = s.size ();
  while (e > b && std::isspace (static_cast<unsigned char> (s[e - 1]))) --e;
  return toUpper (s.substr (b, e - b));
}

std::string MultiQsoSequencer::stripBrackets (std::string const& s)
{
  auto t = upperTrim (s);
  if (t.size () >= 2 && t.front () == '<' && t.back () == '>')
    return t.substr (1, t.size () - 2);
  return t;
}

std::string MultiQsoSequencer::makeWorkedKey (std::string const& call,
                                              std::string const& band,
                                              std::string const& mode)
{
  return toUpper (call) + "|" + toUpper (band) + "|" + toUpper (mode);
}

bool MultiQsoSequencer::isCallActive (std::string const& call) const
{
  for (auto const& s : slots_)
    {
      if (!s.isEmpty () && s.call == call) return true;
    }
  return false;
}

int64_t MultiQsoSequencer::scoreCandidate (DecodedInput const& c) const
{
  // Pack priority rules into a deterministic 64-bit score (higher = better).
  // Top bit band: "Always prioritize needed DXCC" override.
  int64_t score = 0;
  if (priority_.alwaysPrioritizeNeededDxcc && c.neededDxcc)
    {
      score += (int64_t{1} << 56);
    }

  // Up to 5 rules in user order; each gets a disjoint bit-shift weight.
  int shift = 46;
  for (auto const& entry : priority_.rules)
    {
      if (!entry.enabled) continue;
      int64_t val = 0;
      switch (entry.rule)
        {
        case PriorityRule::NeededDxcc:
          val = c.neededDxcc ? 1 : 0;
          break;
        case PriorityRule::NeededDxccOnBand:
          val = c.neededDxccOnBand ? 1 : 0;
          break;
        case PriorityRule::NewCall:
          val = c.newCall ? 1 : 0;
          break;
        case PriorityRule::Distance:
          // Clamp distance to 0..25000 km (fits in 15 bits, scaled to 0..1023)
          val = static_cast<int64_t> (std::max (0.0, std::min (25000.0, c.distanceKm)) / 25.0);
          break;
        case PriorityRule::Snr:
          // Map SNR -50..+50 to 0..100
          val = std::max (-50, std::min (50, c.snr)) + 50;
          break;
        }
      if (shift >= 0)
        {
          score += (val << shift);
          shift -= 11;
        }
    }

  return score;
}

void MultiQsoSequencer::fillSlot (QsoSlot& slot,
                                  DecodedInput const& c,
                                  int txParity,
                                  int64_t nowUtcSec)
{
  int idx = slot.index;
  slot = QsoSlot {};
  slot.index = idx;
  slot.call = stripBrackets (c.fromCall);
  slot.grid = upperTrim (c.grid);
  slot.country = c.country;
  slot.continent = upperTrim (c.continent);
  slot.distanceKm = c.distanceKm;
  slot.snr = c.snr;
  slot.freqHz = c.freqHz;
  slot.txParity = txParity;
  slot.rptSent = formatSnrReport (c.snr);
  slot.neededDxcc = c.neededDxcc;
  slot.neededDxccOnBand = c.neededDxccOnBand;
  slot.newCall = c.newCall;
  slot.tries = 1;
  slot.timeOnUtcSec = nowUtcSec;
  slot.timeOffUtcSec = nowUtcSec;

  if (mode_ == SequencerMode::Hunt)
    {
      slot.step = QsoStep::Grid;
      slot.nextTxMessage = slot.call + " " + myCall_ + " " + myGrid_;
    }
  else
    {
      // Run mode: caller answered our CQ
      if (c.kind == MessageKind::Report)
        {
          slot.rptRcvd = c.report;
          slot.step = QsoStep::RReport;
          slot.nextTxMessage = slot.call + " " + myCall_ + " R" + slot.rptSent;
        }
      else if (c.kind == MessageKind::RReport)
        {
          slot.rptRcvd = c.report;
          slot.step = QsoStep::RR73;
          slot.nextTxMessage = slot.call + " " + myCall_ + " RR73";
        }
      else
        {
          slot.step = QsoStep::Report;
          slot.nextTxMessage = slot.call + " " + myCall_ + " " + slot.rptSent;
        }
    }
}

int MultiQsoSequencer::findBumpableSlot () const
{
  // May bump the least-advanced slot that is pre-report (Grid or Report),
  // never a slot at RReport, RR73, or Logged, and never another needed DXCC.
  int bestIdx = -1;
  int bestStep = 99;
  int mostTries = -1;
  for (int i = 0; i < maxQsos_; ++i)
    {
      auto const& s = slots_[static_cast<size_t> (i)];
      if (s.isEmpty ()) continue;
      if (s.neededDxcc) continue;
      if (s.step != QsoStep::Grid && s.step != QsoStep::Report) continue;
      int st = static_cast<int> (s.step);
      if (bestIdx < 0 || st < bestStep || (st == bestStep && s.tries > mostTries))
        {
          bestIdx = i;
          bestStep = st;
          mostTries = s.tries;
        }
    }
  return bestIdx;
}

PeriodResult MultiQsoSequencer::processPeriod (std::vector<DecodedInput> const& decodes,
                                               int rxPeriodParity,
                                               int64_t nowUtcSec,
                                               std::string const& band,
                                               std::string const& mode)
{
  PeriodResult result;
  int const txParity = (rxPeriodParity == 0) ? 1 : 0;

  // Clear slots that finished (Logged) on the previous period so they can refill.
  for (auto& s : slots_)
    {
      if (s.step == QsoStep::Logged)
        {
          int idx = s.index;
          s = QsoSlot {};
          s.index = idx;
        }
    }

  // Step 1: Advance existing active slots from decodes directed to myCall.
  std::vector<bool> slotAdvanced (static_cast<size_t> (maxQsos_), false);

  for (auto const& d : decodes)
    {
      if (stripBrackets (d.toCall) != myCall_) continue;
      std::string from = stripBrackets (d.fromCall);
      if (from.empty ()) continue;

      for (int i = 0; i < maxQsos_; ++i)
        {
          auto& s = slots_[static_cast<size_t> (i)];
          if (s.isEmpty () || s.step == QsoStep::Logged) continue;
          if (s.call != from) continue;

          s.snr = d.snr;
          s.freqHz = d.freqHz;
          s.timeOffUtcSec = nowUtcSec;
          if (s.grid.empty () && !d.grid.empty ()) s.grid = upperTrim (d.grid);

          bool completedNow = false;
          if (d.kind == MessageKind::Report && (s.step == QsoStep::Grid || s.step == QsoStep::Report))
            {
              s.rptRcvd = d.report;
              s.step = QsoStep::RReport;
              s.nextTxMessage = s.call + " " + myCall_ + " R" + s.rptSent;
              s.tries = 1;
              slotAdvanced[static_cast<size_t> (i)] = true;
            }
          else if (d.kind == MessageKind::RReport && (s.step == QsoStep::Grid || s.step == QsoStep::Report || s.step == QsoStep::RReport))
            {
              s.rptRcvd = d.report;
              s.step = QsoStep::RR73;
              s.nextTxMessage = s.call + " " + myCall_ + " RR73";
              s.tries = 1;
              slotAdvanced[static_cast<size_t> (i)] = true;
            }
          else if ((d.kind == MessageKind::RR73 || d.kind == MessageKind::RRR)
                   && (s.step == QsoStep::Report || s.step == QsoStep::RReport || s.step == QsoStep::RR73))
            {
              s.step = QsoStep::Logged;
              s.nextTxMessage = s.call + " " + myCall_ + " 73";
              slotAdvanced[static_cast<size_t> (i)] = true;
              completedNow = true;
            }
          else if (d.kind == MessageKind::SeventyThree && (s.step == QsoStep::RR73 || s.step == QsoStep::RReport))
            {
              s.step = QsoStep::Logged;
              s.nextTxMessage.clear ();
              slotAdvanced[static_cast<size_t> (i)] = true;
              completedNow = true;
            }

          if (completedNow)
            {
              CompletedQso q;
              q.call = s.call;
              q.grid = s.grid;
              q.country = s.country;
              q.rptSent = s.rptSent;
              q.rptRcvd = s.rptRcvd;
              q.band = band;
              q.mode = mode;
              q.distanceKm = s.distanceKm;
              q.freqHz = s.freqHz;
              q.timeOnUtcSec = s.timeOnUtcSec;
              q.timeOffUtcSec = nowUtcSec;
              result.completed.push_back (q);
              sessionWorked_.insert (makeWorkedKey (s.call, band, mode));
            }
          break;
        }
    }

  // Step 2: Increment tries on non-advancing slots; drop after maxTries_ tries.
  for (int i = 0; i < maxQsos_; ++i)
    {
      auto& s = slots_[static_cast<size_t> (i)];
      if (s.isEmpty () || s.step == QsoStep::Logged) continue;
      if (slotAdvanced[static_cast<size_t> (i)]) continue;

      if (s.tries >= maxTries_)
        {
          result.droppedCalls.push_back (s.call);
          int idx = s.index;
          s = QsoSlot {};
          s.index = idx;
        }
      else
        {
          s.tries += 1;
        }
    }

  // Determine required TX parity if any active slots exist (Hunt mode keeps
  // all slots on the same TX parity).
  int lockedTxParity = -1;
  for (auto const& s : slots_)
    {
      if (!s.isEmpty () && s.step != QsoStep::Logged)
        {
          lockedTxParity = s.txParity;
          break;
        }
    }

  // Step 3: Collect and score candidate new callers.
  struct ScoredCandidate {
    DecodedInput const * input;
    int64_t score;
    size_t order;
  };
  std::vector<ScoredCandidate> candidates;
  candidates.reserve (decodes.size ());

  std::unordered_set<std::string> seenInPeriod;
  for (size_t idx = 0; idx < decodes.size (); ++idx)
    {
      auto const& d = decodes[idx];
      std::string from = stripBrackets (d.fromCall);
      if (from.empty () || from == myCall_) continue;
      if (d.dupeOnBandMode) continue;
      if (isCallActive (from)) continue;
      if (sessionWorked_.count (makeWorkedKey (from, band, mode)) > 0) continue;
      if (!seenInPeriod.insert (from).second) continue;

      if (mode_ == SequencerMode::Run)
        {
          if (stripBrackets (d.toCall) != myCall_) continue;
          if (d.kind != MessageKind::Grid && d.kind != MessageKind::Report && d.kind != MessageKind::RReport)
            continue;
        }
      else
        {
          // Hunt mode: answer CQs on the same TX parity, honoring directed CQs.
          if (d.kind != MessageKind::CQ) continue;
          if (lockedTxParity >= 0 && txParity != lockedTxParity) continue;
          if (!isDirectedCqAllowed (d.directedTarget, myContinent_, myCountry_, d.continent))
            continue;
        }

      candidates.push_back ({&d, scoreCandidate (d), idx});
    }

  std::stable_sort (candidates.begin (), candidates.end (),
                    [] (ScoredCandidate const& a, ScoredCandidate const& b) {
                      if (a.score != b.score) return a.score > b.score;
                      return a.order < b.order;
                    });

  // Step 4: Fill empty slots, then allow needed DXCC to bump a pre-report slot.
  size_t candIdx = 0;
  for (int i = 0; i < maxQsos_ && candIdx < candidates.size (); ++i)
    {
      auto& s = slots_[static_cast<size_t> (i)];
      if (s.isEmpty ())
        {
          fillSlot (s, *candidates[candIdx].input, txParity, nowUtcSec);
          ++candIdx;
        }
    }

  if (priority_.alwaysPrioritizeNeededDxcc)
    {
      for (; candIdx < candidates.size (); ++candIdx)
        {
          auto const& c = *candidates[candIdx].input;
          if (!c.neededDxcc) continue;
          int bumpIdx = findBumpableSlot ();
          if (bumpIdx < 0) break;
          result.bumpedCalls.push_back (slots_[static_cast<size_t> (bumpIdx)].call);
          fillSlot (slots_[static_cast<size_t> (bumpIdx)], c, txParity, nowUtcSec);
        }
    }

  // If Run mode and at least one slot is empty, record the CQ message.
  // TODO(Phase 2 TX): CQ level follows Max QSOs (constant per-stream level).
  if (mode_ == SequencerMode::Run && !myCall_.empty ())
    {
      bool anyEmpty = false;
      for (auto const& s : slots_)
        {
          if (s.isEmpty ()) { anyEmpty = true; break; }
        }
      if (anyEmpty)
        {
          result.cqMessage = "CQ " + myCall_ + (myGrid_.empty () ? "" : (" " + myGrid_));
        }
    }

  result.qsoSlots = slots_;
  return result;
}

} // namespace omnijt
