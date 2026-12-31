// JTverse, GPL-3, derived from WSJT-X/WSJT-Z

#include "jtverse/src/MultiQsoSequencer.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <cstdio>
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

struct RuleInfo { PriorityRule rule; char const * name; char const * label; bool defaultEnabled; };

RuleInfo const kRules[] = {
  {PriorityRule::NeededDxcc,        "NeededDxcc",        "Needed DXCC", true},
  {PriorityRule::NeededDxccOnBand,  "NeededDxccOnBand",  "Needed DXCC on this band", true},
  {PriorityRule::NewCall,           "NewCall",           "New callsign (never worked)", true},
  {PriorityRule::Distance,          "Distance",          "Distance (furthest first)", true},
  {PriorityRule::Snr,               "Snr",               "Signal strength (strongest first)", true},
  {PriorityRule::NeededCqZone,      "NeededCqZone",      "Needed CQ zone", false},
  {PriorityRule::NeededItuZone,     "NeededItuZone",     "Needed ITU zone", false},
  {PriorityRule::NeededGrid,        "NeededGrid",        "Needed grid square", false},
  {PriorityRule::NeededPrefix,      "NeededPrefix",      "Needed prefix", false},
  {PriorityRule::NeededContinent,   "NeededContinent",   "Needed continent", false},
  {PriorityRule::NeededState,       "NeededState",       "Needed US state", false},
  {PriorityRule::LotwUser,          "LotwUser",          "LoTW user", true},
  {PriorityRule::SteadySnr,         "SteadySnr",         "Steady signal (SNR not fading)", false},
  {PriorityRule::PreferCallersToMe, "PreferCallersToMe", "Prefer stations calling me", false},
  {PriorityRule::AvoidPileups,      "AvoidPileups",      "Avoid pileups (fewest callers first)", false},
  {PriorityRule::PotaSota,          "PotaSota",          "POTA / SOTA / special event CQ", false},
  {PriorityRule::Favorites,         "Favorites",         "Favorites list", false},
  {PriorityRule::FirstComeTiebreak, "FirstComeTiebreak", "First decoded wins ties", false},
};

std::string trimCopy (std::string const& s)
{
  size_t b = 0;
  while (b < s.size () && std::isspace (static_cast<unsigned char> (s[b]))) ++b;
  size_t e = s.size ();
  while (e > b && std::isspace (static_cast<unsigned char> (s[e - 1]))) --e;
  return s.substr (b, e - b);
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

std::string priorityRuleName (PriorityRule r)
{
  for (auto const& ri : kRules) if (ri.rule == r) return ri.name;
  return "Snr";
}

std::string priorityRuleLabel (PriorityRule r)
{
  for (auto const& ri : kRules) if (ri.rule == r) return ri.label;
  return "";
}

bool priorityRuleFromName (std::string const& name, PriorityRule& out)
{
  std::string const n = toUpper (trimCopy (name));
  for (auto const& ri : kRules)
    {
      if (toUpper (ri.name) == n) { out = ri.rule; return true; }
    }
  return false;
}

std::vector<PriorityRule> allPriorityRules ()
{
  std::vector<PriorityRule> out;
  for (auto const& ri : kRules) out.push_back (ri.rule);
  return out;
}

PriorityConfig PriorityConfig::defaults ()
{
  PriorityConfig cfg;
  cfg.alwaysPrioritizeNeededDxcc = true;
  cfg.prioritizeCallers = true;
  for (auto const& ri : kRules) cfg.rules.push_back ({ri.rule, ri.defaultEnabled});
  return cfg;
}

bool PriorityConfig::isEnabled (PriorityRule r) const
{
  for (auto const& e : rules) if (e.rule == r) return e.enabled;
  return false;
}

std::string PriorityConfig::serialize () const
{
  std::ostringstream oss;
  for (size_t i = 0; i < rules.size (); ++i)
    {
      if (i > 0) oss << ',';
      oss << priorityRuleName (rules[i].rule) << ':' << (rules[i].enabled ? '1' : '0');
    }
  return oss.str ();
}

PriorityConfig PriorityConfig::deserialize (std::string const& s)
{
  if (trimCopy (s).empty ()) return defaults ();
  PriorityConfig cfg;
  cfg.alwaysPrioritizeNeededDxcc = true;
  cfg.prioritizeCallers = true;
  std::istringstream iss (s);
  std::string item;
  while (std::getline (iss, item, ','))
    {
      auto pos = item.find (':');
      std::string name = (pos == std::string::npos) ? item : item.substr (0, pos);
      std::string flag = (pos == std::string::npos) ? "1" : trimCopy (item.substr (pos + 1));
      bool enabled = !(flag == "0" || toUpper (flag) == "FALSE" || toUpper (flag) == "OFF");
      PriorityRule rule;
      if (!priorityRuleFromName (name, rule)) continue; // unknown names ignored
      bool dup = false;
      for (auto const& e : cfg.rules) if (e.rule == rule) { dup = true; break; }
      if (!dup) cfg.rules.push_back ({rule, enabled});
    }
  // Append rules missing from an older string, with their defaults.
  for (auto const& ri : kRules)
    {
      bool present = false;
      for (auto const& e : cfg.rules) if (e.rule == ri.rule) { present = true; break; }
      if (!present) cfg.rules.push_back ({ri.rule, ri.defaultEnabled});
    }
  return cfg;
}

std::string serializeCallList (std::unordered_set<std::string> const& calls)
{
  std::vector<std::string> v (calls.begin (), calls.end ());
  std::sort (v.begin (), v.end ());
  std::string out;
  for (auto const& c : v)
    {
      if (!out.empty ()) out += ',';
      out += c;
    }
  return out;
}

std::unordered_set<std::string> deserializeCallList (std::string const& s)
{
  std::unordered_set<std::string> out;
  std::string cur;
  auto flush = [&] () {
    std::string t = toUpper (trimCopy (cur));
    if (!t.empty ()) out.insert (t);
    cur.clear ();
  };
  for (char ch : s)
    {
      if (ch == ',' || ch == ';' || ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') flush ();
      else cur += ch;
    }
  flush ();
  return out;
}

std::string CompletedQso::dedupeKey () const
{
  std::string key = toUpper (call) + "|" + toUpper (band) + "|" + toUpper (mode);
  // An operator-confirmed repeat on-air contact is a separate log entry.
  if (live) key += "|" + std::to_string (timeOnUtcSec) + "|" + std::to_string (timeOffUtcSec);
  return key;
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
  int const next = std::max (1, std::min (3, maxQsos));
  if (singleUsed_ && next != maxQsos_)
    {
      clearSingle ();
    }
  maxQsos_ = next;
  if (maxQsos_ <= 1 && slots_.size () > 1)
    {
      if (drainCutoffGen_ == 0) drainCutoffGen_ = slotGen_;
    }
  else if (maxQsos_ > 1)
    {
      drainCutoffGen_ = 0;
    }
  // G4: lowering Max QSOs mid-QSO never drops active slots. Only grow if
  // needed, or trim trailing empty/finished slots above the new limit.
  if (slots_.size () < static_cast<size_t> (maxQsos_))
    {
      slots_.resize (static_cast<size_t> (maxQsos_));
    }
  else
    {
      pruneExtraSlots ();
    }
  for (size_t i = 0; i < slots_.size (); ++i)
    {
      slots_[i].index = static_cast<int> (i);
    }
}

bool MultiQsoSequencer::hasActiveSlots () const
{
  for (auto const& s : slots_)
    {
      if (!s.isEmpty () && s.step != QsoStep::Logged) return true;
    }
  return false;
}

bool MultiQsoSequencer::hasDrainingSlots () const
{
  if (maxQsos_ > 1 || drainCutoffGen_ == 0) return false;
  for (auto const& s : slots_)
    {
      if (!s.isEmpty () && s.step != QsoStep::Logged
          && s.generation > 0 && s.generation <= drainCutoffGen_)
        {
          return true;
        }
    }
  return false;
}

void MultiQsoSequencer::pruneExtraSlots ()
{
  while (slots_.size () > static_cast<size_t> (maxQsos_)
         && (slots_.back ().isEmpty () || slots_.back ().step == QsoStep::Logged))
    {
      // alpha14 item 6: only wait for QSOs that were already active when Max QSOs
      // was lowered to 1. New picks after the switch do not extend the drain.
      if (maxQsos_ <= 1 && hasDrainingSlots ()) break;
      slots_.pop_back ();
    }
  if (slots_.size () <= static_cast<size_t> (maxQsos_))
    {
      drainCutoffGen_ = 0;
    }
}

void MultiQsoSequencer::setMaxTries (int maxTries)
{
  maxTries_ = std::max (1, maxTries);
}

void MultiQsoSequencer::reset ()
{
  wrapUp_ = false;
  drainCutoffGen_ = 0;
  clearNext ();
  heldLogged_.clear ();
  slots_.resize (static_cast<size_t> (maxQsos_));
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
  // Upper-case, trim and strip hash brackets; the call itself is kept exact.
  return normalizeCall (s);
}

std::string MultiQsoSequencer::makeWorkedKey (std::string const& call,
                                              std::string const& band,
                                              std::string const& mode,
                                              std::string const& utcDay)
{
  (void) utcDay;
  return WorkedIndex::key (call, band, mode);
}

bool MultiQsoSequencer::isCallActive (std::string const& call) const
{
  std::string const base = normalizeCall (call);
  for (auto const& s : slots_)
    {
      if (!s.isEmpty () && normalizeCall (s.call) == base) return true;
    }
  if (hasNext_ && nextStorage_.call == base) return true;
  for (auto const& n : moreNext_) if (n.call == base) return true;
  return false;
}

namespace {

bool isPotaSotaTarget (std::string const& t)
{
  return t == "POTA" || t == "SOTA" || t == "WWFF" || t == "IOTA" || t == "TEST"
      || t == "FD" || t == "WW" || t == "QRP" || t == "COTA" || t == "BOTA"
      || t == "VOTA" || t == "SKCC";
}

} // namespace

std::vector<int64_t> MultiQsoSequencer::rankKeys (DecodedInput const& c, size_t order) const
{
  // One key per active criterion, most significant first. Compared
  // lexicographically, so any number of rules can be ordered without
  // running out of bits in a packed score.
  std::vector<int64_t> keys;
  keys.reserve (priority_.rules.size () + 2);
  if (priority_.alwaysPrioritizeNeededDxcc)
    {
      keys.push_back (c.neededDxcc ? 1 : 0);
    }

  // Decode order is always the final tiebreak, as in alpha2. When the
  // FirstComeTiebreak rule is enabled and placed higher, it is applied at
  // that position instead (same direction: earlier decode wins).
  std::string const from = stripBrackets (c.fromCall);
  for (auto const& entry : priority_.rules)
    {
      if (entry.rule == PriorityRule::FirstComeTiebreak)
        {
          if (entry.enabled) keys.push_back (-static_cast<int64_t> (order));
          continue;
        }
      if (!entry.enabled) continue;
      int64_t val = 0;
      switch (entry.rule)
        {
        case PriorityRule::NeededDxcc:        val = c.neededDxcc ? 1 : 0; break;
        case PriorityRule::NeededDxccOnBand:  val = c.neededDxccOnBand ? 1 : 0; break;
        case PriorityRule::NewCall:           val = c.newCall ? 1 : 0; break;
        case PriorityRule::Distance:
          // 0..25000 km in 25 km steps -> 0..1000
          val = static_cast<int64_t> (std::max (0.0, std::min (25000.0, c.distanceKm)) / 25.0);
          break;
        case PriorityRule::Snr:
          val = std::max (-50, std::min (50, c.snr)) + 50;
          break;
        case PriorityRule::NeededCqZone:      val = c.neededCqZone ? 1 : 0; break;
        case PriorityRule::NeededItuZone:     val = c.neededItuZone ? 1 : 0; break;
        case PriorityRule::NeededGrid:        val = c.neededGrid ? 1 : 0; break;
        case PriorityRule::NeededPrefix:      val = c.neededPrefix ? 1 : 0; break;
        case PriorityRule::NeededContinent:   val = c.neededContinent ? 1 : 0; break;
        case PriorityRule::NeededState:       val = c.neededState ? 1 : 0; break;
        case PriorityRule::LotwUser:          val = c.lotwUser ? 1 : 0; break;
        case PriorityRule::SteadySnr:
          {
            auto it = lastSnr_.find (from);
            // Steady = heard in an earlier period and within 3 dB of that report.
            val = (it != lastSnr_.end () && std::abs (it->second - c.snr) <= 3) ? 1 : 0;
          }
          break;
        case PriorityRule::PreferCallersToMe:
          val = (c.addressedToMe || stripBrackets (c.toCall) == myCall_) ? 1 : 0;
          break;
        case PriorityRule::AvoidPileups:
          // Fewer other callers of the same station is better.
          val = -static_cast<int64_t> (std::max (0, std::min (100, c.pileupCount)));
          break;
        case PriorityRule::PotaSota:
          val = isPotaSotaTarget (toUpper (c.directedTarget)) ? 1 : 0;
          break;
        case PriorityRule::Favorites:
          val = priority_.favorites.count (from) ? 1 : 0;
          break;
        case PriorityRule::FirstComeTiebreak:
          break;
        }
      keys.push_back (val);
    }

  // Final tiebreak: first decoded in the period wins.
  keys.push_back (-static_cast<int64_t> (order));
  return keys;
}

int64_t MultiQsoSequencer::scoreCandidate (DecodedInput const& c) const
{
  // Legacy packed score kept for the timing benchmark and diagnostics.
  // Ranking itself uses rankKeys () so it is not limited by 64 bits.
  int64_t score = 0;
  if (priority_.alwaysPrioritizeNeededDxcc && c.neededDxcc)
    {
      score += (int64_t{1} << 56);
    }
  int shift = 46;
  for (auto const& entry : priority_.rules)
    {
      if (!entry.enabled) continue;
      int64_t val = 0;
      switch (entry.rule)
        {
        case PriorityRule::NeededDxcc:        val = c.neededDxcc ? 1 : 0; break;
        case PriorityRule::NeededDxccOnBand:  val = c.neededDxccOnBand ? 1 : 0; break;
        case PriorityRule::NewCall:           val = c.newCall ? 1 : 0; break;
        case PriorityRule::Distance:
          val = static_cast<int64_t> (std::max (0.0, std::min (25000.0, c.distanceKm)) / 25.0);
          break;
        case PriorityRule::Snr:
          val = std::max (-50, std::min (50, c.snr)) + 50;
          break;
        case PriorityRule::NeededCqZone:      val = c.neededCqZone ? 1 : 0; break;
        case PriorityRule::NeededItuZone:     val = c.neededItuZone ? 1 : 0; break;
        case PriorityRule::NeededGrid:        val = c.neededGrid ? 1 : 0; break;
        case PriorityRule::NeededPrefix:      val = c.neededPrefix ? 1 : 0; break;
        case PriorityRule::NeededContinent:   val = c.neededContinent ? 1 : 0; break;
        case PriorityRule::NeededState:       val = c.neededState ? 1 : 0; break;
        case PriorityRule::LotwUser:          val = c.lotwUser ? 1 : 0; break;
        case PriorityRule::PreferCallersToMe: val = c.addressedToMe ? 1 : 0; break;
        case PriorityRule::PotaSota:          val = isPotaSotaTarget (toUpper (c.directedTarget)) ? 1 : 0; break;
        case PriorityRule::Favorites:         val = priority_.favorites.count (stripBrackets (c.fromCall)) ? 1 : 0; break;
        default: break;
        }
      if (shift >= 0)
        {
          score += ((val & 0x7ff) << shift);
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
  slot.generation = ++slotGen_;
  slot.tries = 1;
  slot.timeOnUtcSec = nowUtcSec;
  slot.timeOffUtcSec = nowUtcSec;

  if (mode_ == SequencerMode::Hunt)
    {
      slot.partnerReplied = false;
      slot.step = QsoStep::Grid;
      slot.nextTxMessage = slot.call + " " + myCall_ + " " + myGrid_;
    }
  else
    {
      // Run mode: caller answered our CQ
      slot.partnerReplied = true;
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

namespace {
// UTC calendar day of a Unix time, as YYYYMMDD.
std::string utcDayOf (int64_t utcSec)
{
  std::time_t t = static_cast<std::time_t> (utcSec);
  std::tm tmv {};
#if defined (_WIN32)
  gmtime_s (&tmv, &t);
#else
  gmtime_r (&t, &tmv);
#endif
  char buf[16];
  std::snprintf (buf, sizeof (buf), "%04d%02d%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
  return std::string (buf);
}
} // namespace

bool MultiQsoSequencer::isDupe (DecodedInput const& d, std::string const& from,
                               std::string const& band, std::string const& mode,
                               int64_t nowUtcSec) const
{
  // Dupe = same exact call, same band, same mode, worked within the dupe window
  // (default rolling 30 days; 0 = any time in the log). Imported log and session.
  // CQ POTA activators only get the short 2 h POTA guard.
  if (isPotaStation (d))
    {
      int64_t const last = std::max (d.logLastWorkedUtcSec, sessionWorked_.lastWorked (from, band, mode));
      return withinPotaGuard (last, nowUtcSec);
    }
  if (d.dupeOnBandMode) return true; // legacy flag from older callers
  if (withinDupeWindow (d.logLastWorkedUtcSec, nowUtcSec, dupeWindowDays_)) return true;
  return isSessionDupe (from, band, mode, nowUtcSec);
}

namespace {
// A CQ, including a station that previously sent CQ.
bool cqInfo (DecodedInput const& d, bool& pota)
{
  DecodedInput orig;
  bool const rawCq = !d.rawMessage.empty () && parseFt8Message (d.rawMessage, orig) && orig.kind == MessageKind::CQ;
  if (d.kind != MessageKind::CQ && !rawCq && d.directedTarget.empty ()) return false;
  pota = normalizeCall (d.directedTarget.empty () && rawCq ? orig.directedTarget : d.directedTarget) == "POTA";
  return true;
}
} // namespace

void MultiQsoSequencer::noteCq (DecodedInput const& d)
{
  bool pota = false;
  std::string const call = normalizeCall (d.fromCall);
  if (!call.empty () && cqInfo (d, pota)) lastCqPota_[call] = pota;
}

bool MultiQsoSequencer::isPotaStation (DecodedInput const& d) const
{
  bool pota = false;
  if (cqInfo (d, pota))
    {
      if (pota) return true;
      // An older CQ line clicked by the operator: the most recent CQ also counts.
    }
  auto it = lastCqPota_.find (normalizeCall (d.fromCall));
  return it != lastCqPota_.end () && it->second;
}

bool MultiQsoSequencer::autoDupe (DecodedInput const& d, int64_t lastWorkedUtcSec, int64_t nowUtcSec) const
{
  if (isPotaStation (d)) return withinPotaGuard (lastWorkedUtcSec, nowUtcSec);
  return withinDupeWindow (lastWorkedUtcSec, nowUtcSec, dupeWindowDays_);
}

bool MultiQsoSequencer::manualNeedsDupeArm (DecodedInput const& d, int64_t lastWorkedUtcSec, int64_t nowUtcSec) const
{
  if (isPotaStation (d)) return false;
  return lastWorkedUtcSec >= 0 && withinDupeWindow (lastWorkedUtcSec, nowUtcSec, 1);
}

int64_t MultiQsoSequencer::sessionLastWorked (std::string const& call, std::string const& band, std::string const& mode) const
{
  return sessionWorked_.lastWorked (call, band, mode);
}

bool MultiQsoSequencer::isSessionDupe (std::string const& call, std::string const& band, std::string const& mode, int64_t nowUtcSec) const
{
  return withinDupeWindow (sessionWorked_.lastWorked (call, band, mode), nowUtcSec, dupeWindowDays_);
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
      if (s.pinned || s.paused) continue;   // alpha4: operator picks are never auto-bumped
      // alpha11: Report means we answered a station that called us with a signal
      // report. That QSO has started and is kept through its tries.
      if (s.step != QsoStep::Grid) continue;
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

int MultiQsoSequencer::findUnansweredBumpableSlot () const
{
  // alpha14 item 4: may replace a slot that has had at least one try with no
  // reply from its partner. Never replace a needed DXCC, pinned/paused slot,
  // or any slot whose partner has sent us anything.
  int bestIdx = -1;
  int mostTries = -1;
  for (int i = 0; i < maxQsos_; ++i)
    {
      auto const& s = slots_[static_cast<size_t> (i)];
      if (s.isEmpty ()) continue;
      if (s.neededDxcc) continue;
      if (s.pinned || s.paused) continue;
      if (s.partnerReplied || s.step != QsoStep::Grid) continue;
      if (!s.transmitted && s.tries < 2) continue;
      if (bestIdx < 0 || s.tries > mostTries)
        {
          bestIdx = i;
          mostTries = s.tries;
        }
    }
  return bestIdx;
}

// tweaks: abandoned-station cool-down.
void MultiQsoSequencer::syncCooldownContext (std::string const& band, std::string const& mode)
{
  std::string const b = upperTrim (band), m = upperTrim (mode);
  if ((!cooldownBand_.empty () && cooldownBand_ != b) || (!cooldownMode_.empty () && cooldownMode_ != m))
    {
      // Band or mode change clears cool-downs, same as slots.
      abandonCooldown_.clear ();
      singleCooldown_.clear ();
    }
  cooldownBand_ = b;
  cooldownMode_ = m;
}

void MultiQsoSequencer::noteAbandoned (std::string const& call, int64_t nowUtcSec)
{
  if (abandonCooldownMin_ <= 0) return;
  std::string const c = normalizeCall (call);
  if (c.empty ()) return;
  abandonCooldown_[c] = nowUtcSec + static_cast<int64_t> (abandonCooldownMin_) * 60;
}

bool MultiQsoSequencer::isCoolingDown (std::string const& call, int64_t nowUtcSec) const
{
  if (abandonCooldownMin_ <= 0) return false;
  auto it = abandonCooldown_.find (normalizeCall (call));
  return it != abandonCooldown_.end () && nowUtcSec < it->second;
}

void MultiQsoSequencer::clearCooldown (std::string const& call)
{
  std::string const c = normalizeCall (call);
  abandonCooldown_.erase (c);
  singleCooldown_.erase (c);
}

PeriodResult MultiQsoSequencer::processPeriod (std::vector<DecodedInput> const& decodes,
                                               int rxPeriodParity,
                                               int64_t nowUtcSec,
                                               std::string const& band,
                                               std::string const& mode)
{
  PeriodResult result;
  syncCooldownContext (band, mode);
  // A station that calls us directly during its cool-down ends that cool-down
  // and is handled under the normal caller rules (dupes, filters, priority).
  for (auto const& d : decodes)
    {
      std::string const from = normalizeCall (d.fromCall);
      if (from.empty () || from == normalizeCall (myCall_) || normalizeCall (d.toCall) != normalizeCall (myCall_))
        continue;
      if (d.kind == MessageKind::CQ) continue;
      if (abandonCooldown_.count (from) || (singleBridge_ && singleCooldown_.count (from)))
        {
          bool const wasCooling = isCoolingDown (from, nowUtcSec)
            || (singleCooldown_.count (from) && abandonCooldownMin_ > 0 && nowUtcSec < singleCooldown_[from]);
          clearCooldown (from);
          if (wasCooling)
            {
              SequencerEventInfo ev;
              ev.type = "cooldown";
              ev.call = from;
              ev.reason = "cool-down cleared: station called us directly";
              ev.message = d.rawMessage;
              ev.txParity = rxPeriodParity == 0 ? 1 : 0;
              emitEvent (ev);
            }
        }
    }
  for (auto const& d : decodes) noteCq (d);
  int const txParity = (rxPeriodParity == 0) ? 1 : 0;
  int const slotCount = static_cast<int> (slots_.size ());
  bool const multi = (maxQsos_ > 1 || slotCount > 1) && !singleBridge_;
  std::vector<bool> newlyPlaced (static_cast<size_t> (slotCount), false);
  std::vector<bool> loggedBefore (slots_.size (), false);
  for (size_t i = 0; i < slots_.size (); ++i) loggedBefore[i] = slots_[i].step == QsoStep::Logged;
  if (multi)
    {
      setQueueContext (band, mode);
      for (size_t i = 0; i < slots_.size (); ++i)
        {
          newlyPlaced[i] = slots_[i].fresh;
          slots_[i].fresh = false;
        }
      pruneCallers (nowUtcSec);
    }

  // Clear slots that finished (Logged) on the previous period so they can refill.
  // alpha4: the finished QSO moves to the Recent row now.
  if (!lateDecode_) for (auto& s : slots_)
    {
      if (s.step == QsoStep::Logged)
        {
          int idx = s.index;
          for (auto it = heldLogged_.begin (); it != heldLogged_.end (); ++it)
            {
              if (normalizeCall (it->call) == normalizeCall (s.call))
                {
                  result.released.push_back (*it);
                  heldLogged_.erase (it);
                  break;
                }
            }
          s = QsoSlot {};
          s.index = idx;
        }
    }

  // alpha4: a manual pick waiting in Next takes the first slot that frees up.
  // alpha9: callers left over from earlier periods are retained as well.
  if (multi && !wrapUp_)
    {
      promoteNext (nowUtcSec, &result);
      for (int i = 0; i < slotCount; ++i)
        if (slots_[static_cast<size_t> (i)].fresh)
          { newlyPlaced[static_cast<size_t> (i)] = true; slots_[static_cast<size_t> (i)].fresh = false; }
      // Previously waiting callers get priority-ordered access along with new ones below.
    }
  else if (!wrapUp_) promoteNext (nowUtcSec, &result);

  // alpha12 item 7: on a late decode pass of the same period, if a station in an
  // active slot (not yet transmitted to) decoded with a better SNR, update its
  // sent report so our TX report matches the dedupe-kept SNR shown on screen.
  if (lateDecode_)
    {
      for (auto const& d : decodes)
        {
          std::string const from = stripBrackets (d.fromCall);
          if (from.empty ()) continue;
          for (int i = 0; i < slotCount; ++i)
            {
              auto& s = slots_[static_cast<size_t> (i)];
              if (s.isEmpty () || s.step == QsoStep::Logged || s.logged || s.transmitted) continue;
              if (stripBrackets (d.toCall) != myCall_) continue;
              if (normalizeCall (s.call) != from) continue;
              if (d.snr > s.snr)
                {
                  s.snr = d.snr;
                  s.rptSent = formatSnrReport (d.snr);
                  if (s.step == QsoStep::Report)
                    s.nextTxMessage = s.call + " " + myCall_ + " " + s.rptSent;
                  else if (s.step == QsoStep::RReport)
                    s.nextTxMessage = s.call + " " + myCall_ + " R" + s.rptSent;
                }
            }
        }
    }

  // Step 1: Advance existing active slots from decodes directed to myCall.
  std::vector<bool> slotAdvanced (static_cast<size_t> (slotCount), false);

  for (auto const& d : decodes)
    {
      if (stripBrackets (d.toCall) != myCall_) continue;
      std::string from = stripBrackets (d.fromCall);
      if (from.empty ()) continue;

      for (int i = 0; i < slotCount; ++i)
        {
          auto& s = slots_[static_cast<size_t> (i)];
          if (s.isEmpty () || s.step == QsoStep::Logged) continue;
          if (normalizeCall (s.call) != from) continue;

          s.partnerReplied = true;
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
              // Hard rule 5: on air (s.transmitted), only complete on received RR73/RRR when
              // our report or R+report was actually sent (offline rx-only tests have !s.transmitted
              // and produce q.live == false).
              bool const reportExchanged = singleBridge_ || !s.transmitted || s.reportSent || s.rReportSent
                                           || !s.rptRcvd.empty ();
              if (reportExchanged)
                {
                  s.step = QsoStep::Logged;
                  s.nextTxMessage = s.call + " " + myCall_ + " 73";
                  slotAdvanced[static_cast<size_t> (i)] = true;
                  completedNow = !s.logged;
                }
            }
          else if (d.kind == MessageKind::SeventyThree
                   && (s.step == QsoStep::RR73 || (s.step == QsoStep::RReport && (!s.transmitted || s.rReportSent))))
            {
              bool const reportExchanged = singleBridge_ || !s.transmitted || s.reportSent || s.rReportSent;
              if (reportExchanged)
                {
                  s.step = QsoStep::Logged;
                  s.nextTxMessage.clear ();
                  slotAdvanced[static_cast<size_t> (i)] = true;
                  completedNow = !s.logged;
                }
            }

          if (singleBridge_ && completedNow)
            {
              s.step = QsoStep::RR73;
              break;
            }
          if (completedNow)
            {
              s.logged = true;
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
              q.txFreqHz = s.txFreqHz;
              q.timeOnUtcSec = s.timeOnUtcSec;
              q.timeOffUtcSec = nowUtcSec;
              q.newDxcc = s.neededDxcc;
              q.newBand = s.neededDxccOnBand;
              q.newCall = s.newCall;
              q.live = s.transmitted;
              result.completed.push_back (q);
              sessionWorked_.note (s.call, band, mode, nowUtcSec);
              heldLogged_.push_back (q);
              SequencerEventInfo ev;
              ev.type = "complete";
              ev.slot = i;
              ev.call = s.call;
              ev.reason = "QSO completed";
              ev.message = s.nextTxMessage;
              ev.retries = s.tries;
              ev.txParity = s.txParity;
              emitEvent (ev);
            }
          break;
        }
    }

  // alpha12 item 4: stock-style logging point. Once we received R+report and
  // transmitted RR73 (s.rr73Sent), the QSO is complete and logged immediately
  // without waiting for the partner's final 73. The slot stays in QsoStep::RR73
  // to send courtesy RR73 repeats up to maxTries_ if the partner didn't copy.
  appendRr73SentCompletions (result, nowUtcSec, band, mode);

  // Step 2: Increment tries on non-advancing slots; drop after maxTries_ tries.
  for (int i = 0; i < slotCount; ++i)
    {
      auto& s = slots_[static_cast<size_t> (i)];
      if (s.isEmpty () || s.step == QsoStep::Logged) continue;
      if (slotAdvanced[static_cast<size_t> (i)])
        {
          s.txPendingReply = false;
          continue;
        }
      if (s.paused) continue;   // alpha4: paused slots are not counted toward the retry limit
      if (multi && lateDecode_) continue;
      if (multi && newlyPlaced[static_cast<size_t> (i)]) continue;
      if (multi && operatorManual_ && s.pinned) continue; // operator decides when to drop a manual pick
      if (multi && !singleBridge_)
        {
          // G2: only count retries on the slot's partner RX cycle and only if we actually
          // transmitted to this slot since the last check.
          if (txParity != s.txParity) continue;
          if (!s.txPendingReply) continue;
          s.txPendingReply = false;
        }

      if (singleBridge_)
        {
          if (s.pinned || s.paused) continue;
          if (singleTxCount_ < 3)
            {
              s.tries = singleTxCount_ + 1;
              continue;
            }
          SequencerEventInfo ev;
          ev.type = "abandon";
          ev.slot = i;
          ev.call = s.call;
          ev.reason = "single QSO: no reply after 3 tries";
          ev.retries = singleTxCount_;
          ev.txParity = s.txParity;
          result.droppedCalls.push_back (s.call);
          emitEvent (ev);
          if (abandonCooldownMin_ > 0)
            singleCooldown_[normalizeCall (s.call)] = nowUtcSec + static_cast<int64_t> (abandonCooldownMin_) * 60;
          noteAbandoned (s.call, nowUtcSec);
          s = QsoSlot {};
          s.index = i;
          continue;
        }
      if (s.tries >= maxTries_)
        {
          if (s.logged)
            {
              // Already logged when RR73 went out; courtesy repeats are done.
              for (auto it = heldLogged_.begin (); it != heldLogged_.end (); ++it)
                {
                  if (normalizeCall (it->call) == normalizeCall (s.call))
                    {
                      result.released.push_back (*it);
                      heldLogged_.erase (it);
                      break;
                    }
                }
            }
          else
            {
              result.droppedCalls.push_back (s.call);
              SequencerEventInfo ev;
              ev.type = "abandon";
              ev.slot = i;
              ev.call = s.call;
              ev.reason = "no reply after " + std::to_string (maxTries_) + " tries";
              ev.retries = s.tries;
              ev.txParity = s.txParity;
              emitEvent (ev);
              // tweaks: automation gave up on this station; cool it down, unless
              // the station is still calling us (it did answer; it just did not
              // advance), in which case it stays eligible.
              bool stillCallingUs = false;
              for (auto const& dd : decodes)
                {
                  if (normalizeCall (dd.fromCall) == normalizeCall (s.call)
                      && stripBrackets (dd.toCall) == myCall_)
                    stillCallingUs = true;
                }
              if (!stillCallingUs) noteAbandoned (s.call, nowUtcSec);
            }
          int idx = s.index;
          s = QsoSlot {};
          s.index = idx;
        }
      else
        {
          s.tries += 1;
          SequencerEventInfo ev;
          ev.type = "retry";
          ev.slot = i;
          ev.call = s.call;
          ev.reason = "try " + std::to_string (s.tries) + "/" + std::to_string (maxTries_);
          ev.message = s.nextTxMessage;
          ev.retries = s.tries;
          ev.txParity = s.txParity;
          emitEvent (ev);
        }
    }

  // alpha14 item 3: in Wrap Up mode, drop any unreplied slot, skip all new picks
  // and CQ, and signal wrapUpDone once every remaining live slot finishes.
  if (wrapUp_)
    {
      for (int i = 0; i < slotCount; ++i)
        {
          auto& s = slots_[static_cast<size_t> (i)];
          if (!s.isEmpty () && s.step != QsoStep::Logged && !s.partnerReplied)
            {
              SequencerEventInfo ev;
              ev.type = "abandon";
              ev.slot = i;
              ev.call = s.call;
              ev.reason = "wrap-up: no reply yet";
              ev.retries = s.tries;
              ev.txParity = s.txParity;
              result.droppedCalls.push_back (s.call);
              emitEvent (ev);
              int idx = s.index;
              s = QsoSlot {};
              s.index = idx;
            }
        }
      pruneExtraSlots ();
      if (!hasActiveSlots ())
        {
          wrapUp_ = false;
          result.wrapUpDone = true;
        }
      if (!lateDecode_) lastSnr_.clear ();
      for (auto const& d : decodes)
        {
          std::string const from = stripBrackets (d.fromCall);
          if (!from.empty ())
            {
              auto it = lastSnr_.find (from);
              if (it == lastSnr_.end () || d.snr > it->second) lastSnr_[from] = d.snr;
            }
        }
      result.qsoSlots = slots_;
      return result;
    }

  // tweaks: a partner RR73/RRR/73 that decoded late (after this period's TX was
  // decided) completes the QSO. If nothing more is owed to that partner (we owe
  // no courtesy 73), free the slot now so the late pass can place a waiting
  // caller or the next pick, which reaches the air through the existing faded
  // late-swap path. Logging already happened above (completedNow is guarded by
  // !s.logged), so nothing is logged twice. A slot that still owes a courtesy
  // 73 keeps it and is freed on the next period as before.
  if (lateDecode_ && multi)
    {
      for (int i = 0; i < slotCount; ++i)
        {
          auto& s = slots_[static_cast<size_t> (i)];
          if (s.step != QsoStep::Logged || !s.nextTxMessage.empty ()) continue;
          // Only a QSO that completed on this late pass; one already Logged by the
          // early pass keeps its card until the next period, as before.
          if (static_cast<size_t> (i) < loggedBefore.size () && loggedBefore[static_cast<size_t> (i)]) continue;
          int idx = s.index;
          for (auto it = heldLogged_.begin (); it != heldLogged_.end (); ++it)
            {
              if (normalizeCall (it->call) == normalizeCall (s.call))
                {
                  result.released.push_back (*it);
                  heldLogged_.erase (it);
                  break;
                }
            }
          SequencerEventInfo ev;
          ev.type = "release";
          ev.slot = i;
          ev.call = s.call;
          ev.reason = "late end-of-QSO decode: slot freed in the same cycle";
          ev.txParity = s.txParity;
          emitEvent (ev);
          s = QsoSlot {};
          s.index = idx;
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
    std::vector<int64_t> keys;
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
      // Hard dupe gate, before any priority scoring, for both Run and Hunt:
      // worked on this band and mode per the imported log, or completed
      // earlier in this session (kept in memory). Dupes never enter the
      // candidate list, so they can neither be picked nor bumped in.
      if (isDupe (d, from, band, mode, nowUtcSec)) continue;
      if (isCallActive (from)) continue;
      // tweaks: skip stations cooling down after automation abandoned them.
      // Applies to needed DXCC too: one that ignored 3 calls still cools down.
      if (isCoolingDown (from, nowUtcSec)) continue;
      if (singleBridge_)
        {
          auto cooldown = singleCooldown_.find (normalizeCall (from));
          if (abandonCooldownMin_ > 0 && cooldown != singleCooldown_.end ())
            {
              if (nowUtcSec < cooldown->second) continue;
              singleCooldown_.erase (cooldown);
            }
        }
      if (priority_.blocklist.count (from) > 0 || priority_.blocklist.count (normalizeCall (d.fromCall)) > 0) continue;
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

      candidates.push_back ({&d, scoreCandidate (d), rankKeys (d, idx), idx});
    }

  std::stable_sort (candidates.begin (), candidates.end (),
                    [] (ScoredCandidate const& a, ScoredCandidate const& b) {
                      if (a.keys != b.keys) return a.keys > b.keys;
                      return a.order < b.order;
                    });

  // alpha9: merge callers remembered from earlier periods. Keep one copy of
  // each caller; anything not placed remains available for a later freed slot.
  std::vector<DecodedInput> remembered;
  if (multi)
    {
      rememberCallers (decodes, rxPeriodParity, nowUtcSec);
      pruneCallers (nowUtcSec);
      if (mode_ == SequencerMode::Run || operatorManual_)
        {
          remembered.reserve (waitingCallers_.size ());
          for (auto const& w : waitingCallers_) remembered.push_back (w.input);
          candidates.clear ();
          for (size_t i = 0; i < waitingCallers_.size (); ++i)
            {
              auto const& w = waitingCallers_[i];
              int const locked = this->MultiQsoSequencer::lockedTxParity ();
              if (locked >= 0 && w.txParity != locked) continue;
              if (isCoolingDown (w.input.fromCall, nowUtcSec)) continue;   // tweaks
              candidates.push_back ({&remembered[i], scoreCandidate (w.input), rankKeys (w.input, i), i});
            }
          std::stable_sort (candidates.begin (), candidates.end (),
                            [] (ScoredCandidate const& a, ScoredCandidate const& b) {
                              if (a.keys != b.keys) return a.keys > b.keys;
                              return a.order < b.order;
                            });
        }
    }

  // Step 4: Fill empty slots, then allow needed DXCC (and prioritized callers) to bump.
  std::unordered_set<size_t> usedMulti;
  size_t candIdx = 0;

  // alpha14 item 4: in Hunt mode with prioritizeCallers ON, a station calling us
  // directly takes the next free slot ahead of normal CQs, but never ahead of a
  // needed new DXCC when alwaysPrioritizeNeededDxcc is enabled.
  if (multi && !operatorManual_ && mode_ == SequencerMode::Hunt && priority_.prioritizeCallers)
    {
      // First place any needed-DXCC CQ candidates if alwaysPrioritizeNeededDxcc is ON.
      if (priority_.alwaysPrioritizeNeededDxcc)
        {
          for (int i = 0; i < maxQsos_ && candIdx < candidates.size (); ++i)
            {
              auto& s = slots_[static_cast<size_t> (i)];
              if (!s.isEmpty ()) continue;
              if (!candidates[candIdx].input->neededDxcc) break;
              fillSlot (s, *candidates[candIdx].input, txParity, nowUtcSec);
              SequencerEventInfo ev;
              ev.type = "pick";
              ev.slot = s.index;
              ev.call = s.call;
              ev.score = static_cast<double> (candidates[candIdx].score);
              ev.reason = "hunt: needed DXCC CQ picked by priority";
              ev.message = s.nextTxMessage;
              ev.retries = s.tries;
              ev.txParity = txParity;
              emitEvent (ev);
              ++candIdx;
            }
        }
      // Next place waiting callers into any remaining free slots.
      for (int i = 0; i < maxQsos_; ++i)
        {
          auto& s = slots_[static_cast<size_t> (i)];
          if (!s.isEmpty ()) continue;
          int const best = bestCaller (nowUtcSec);
          if (best < 0) break;
          WaitingCaller w = waitingCallers_[static_cast<size_t> (best)];
          waitingCallers_.erase (waitingCallers_.begin () + best);
          SequencerMode const savedMode = mode_;
          mode_ = SequencerMode::Run;
          fillSlot (s, w.input, w.txParity, nowUtcSec);
          mode_ = savedMode;
          SequencerEventInfo ev;
          ev.type = "pick";
          ev.slot = s.index;
          ev.call = s.call;
          ev.score = static_cast<double> (scoreCandidate (w.input));
          ev.reason = "caller prioritized into free slot";
          ev.message = s.nextTxMessage;
          ev.retries = s.tries;
          ev.txParity = w.txParity;
          emitEvent (ev);
        }
    }

  for (int i = 0; i < maxQsos_ && candIdx < candidates.size (); ++i)
    {
      auto& s = slots_[static_cast<size_t> (i)];
      if (s.isEmpty () && multi && (mode_ == SequencerMode::Run || operatorManual_))
        {
          // Skip candidates on a different cycle from the one now in use.
          int chosen = -1;
          int chosenTx = txParity;
          auto findTx = [&] (DecodedInput const& d) {
            for (auto const& w : waitingCallers_)
              if (normalizeCall (w.input.fromCall) == normalizeCall (d.fromCall)) return w.txParity;
            return txParity;
          };
          for (size_t k = 0; k < candidates.size (); ++k)
            {
              if (usedMulti.count (k)) continue;
              int const ct = findTx (*candidates[k].input);
              int const locked = this->MultiQsoSequencer::lockedTxParity ();
              if (locked >= 0 && ct != locked) continue;
              chosen = static_cast<int> (k);
              chosenTx = ct;
              break;
            }
          if (chosen < 0) break;
          size_t const k = static_cast<size_t> (chosen);
          usedMulti.insert (k);
          SequencerMode const savedMode = mode_;
          mode_ = SequencerMode::Run;
          fillSlot (s, *candidates[k].input, chosenTx, nowUtcSec);
          mode_ = savedMode;
          SequencerEventInfo ev;
          ev.type = "pick";
          ev.slot = s.index;
          ev.call = s.call;
          ev.score = static_cast<double> (candidates[k].score);
          ev.reason = "run: caller picked by priority";
          ev.message = s.nextTxMessage;
          ev.retries = s.tries;
          ev.txParity = chosenTx;
          emitEvent (ev);
        }
      else if (s.isEmpty ())
        {
          fillSlot (s, *candidates[candIdx].input, txParity, nowUtcSec);
          {
            SequencerEventInfo ev;
            ev.type = "pick";
            ev.slot = s.index;
            ev.call = s.call;
            ev.score = static_cast<double> (candidates[candIdx].score);
            ev.reason = (mode_ == SequencerMode::Hunt) ? "hunt: CQ picked by priority" : "run: caller picked by priority";
            ev.message = s.nextTxMessage;
            ev.retries = s.tries;
            ev.txParity = txParity;
            emitEvent (ev);
          }
          ++candIdx;
        }
    }

  if (multi && (mode_ == SequencerMode::Run || operatorManual_))
    {
      // Bumping loop below starts at candIdx; remove already placed candidates.
      std::vector<ScoredCandidate> rest;
      for (size_t k = 0; k < candidates.size (); ++k)
        if (!usedMulti.count (k)) rest.push_back (candidates[k]);
      candidates.swap (rest);
      candIdx = 0;
    }

  if (priority_.alwaysPrioritizeNeededDxcc && !(multi && operatorManual_))
    {
      for (; candIdx < candidates.size (); ++candIdx)
        {
          auto const& c = *candidates[candIdx].input;
          if (!c.neededDxcc) continue;
          if (isDupe (c, stripBrackets (c.fromCall), band, mode, nowUtcSec)) continue;
          // G3: use the remembered caller's txParity and skip if it differs from locked parity.
          int chosenTx = txParity;
          for (auto const& w : waitingCallers_)
            {
              if (normalizeCall (w.input.fromCall) == normalizeCall (c.fromCall))
                {
                  chosenTx = w.txParity;
                  break;
                }
            }
          int const locked = this->MultiQsoSequencer::lockedTxParity ();
          if (locked >= 0 && chosenTx != locked) continue;
          int bumpIdx = findBumpableSlot ();
          if (bumpIdx < 0) break;
          std::string const bumped = slots_[static_cast<size_t> (bumpIdx)].call;
          result.bumpedCalls.push_back (bumped);
          fillSlot (slots_[static_cast<size_t> (bumpIdx)], c, chosenTx, nowUtcSec);
          {
            SequencerEventInfo ev;
            ev.type = "bump";
            ev.slot = bumpIdx;
            ev.call = slots_[static_cast<size_t> (bumpIdx)].call;
            ev.score = static_cast<double> (candidates[candIdx].score);
            ev.reason = "needed DXCC replaced " + bumped;
            ev.other = bumped;
            ev.message = slots_[static_cast<size_t> (bumpIdx)].nextTxMessage;
            ev.retries = slots_[static_cast<size_t> (bumpIdx)].tries;
            ev.txParity = chosenTx;
            emitEvent (ev);
          }
        }
    }

  // alpha14 item 4: when prioritizeCallers is ON and no slot is free, a station
  // calling us replaces a slot that has had >= 1 try with no reply (never a needed
  // DXCC or any slot whose partner has replied). Replaced station stays eligible.
  if (multi && !operatorManual_ && priority_.prioritizeCallers)
    {
      pruneCallers (nowUtcSec);
      while (!waitingCallers_.empty ())
        {
          int const best = bestCaller (nowUtcSec);
          if (best < 0) break;
          int const bumpIdx = findUnansweredBumpableSlot ();
          if (bumpIdx < 0) break;
          WaitingCaller w = waitingCallers_[static_cast<size_t> (best)];
          waitingCallers_.erase (waitingCallers_.begin () + best);
          std::string const bumped = slots_[static_cast<size_t> (bumpIdx)].call;
          result.bumpedCalls.push_back (bumped);
          SequencerMode const savedMode = mode_;
          mode_ = SequencerMode::Run;
          fillSlot (slots_[static_cast<size_t> (bumpIdx)], w.input, w.txParity, nowUtcSec);
          mode_ = savedMode;
          std::string const newCall = slots_[static_cast<size_t> (bumpIdx)].call;
          result.callerBumpNotices.push_back (newCall + " replaced " + bumped);
          SequencerEventInfo ev;
          ev.type = "bump";
          ev.slot = bumpIdx;
          ev.call = newCall;
          ev.score = static_cast<double> (scoreCandidate (w.input));
          ev.reason = "caller replaced unanswered " + bumped;
          ev.other = bumped;
          ev.message = slots_[static_cast<size_t> (bumpIdx)].nextTxMessage;
          ev.retries = slots_[static_cast<size_t> (bumpIdx)].tries;
          ev.txParity = w.txParity;
          emitEvent (ev);
        }
    }

    // G4: once any extra slot above maxQsos_ is empty/finished, trim it.
  pruneExtraSlots ();

  // If Run mode and at least one slot is empty, record the CQ message.
  // TODO(Phase 2 TX): CQ level follows Max QSOs (constant per-stream level).
  if (multi) pruneCallers (nowUtcSec);

  if (mode_ == SequencerMode::Run && !operatorManual_ && !myCall_.empty ())
    {
      int const locked = this->MultiQsoSequencer::lockedTxParity ();
      bool const parityOk = (locked < 0 || locked == txParity);
      int txReadyCount = 0;
      for (int i = 0; i < std::min (maxQsos_, static_cast<int> (slots_.size ())); ++i)
        {
          if (!slots_[static_cast<size_t> (i)].nextTxMessage.empty ()) ++txReadyCount;
        }
      if (parityOk && txReadyCount < maxQsos_)
        {
          result.cqMessage = "CQ " + myCall_ + (myGrid_.empty () ? "" : (" " + myGrid_));
        }
    }

  // SteadySnr compares against the immediately preceding period only; do not
  // wipe the previous period's baseline during a late decode pass of the same period.
  if (!lateDecode_)
    {
      lastSnr_.clear ();
    }
  for (auto const& d : decodes)
    {
      std::string const from = stripBrackets (d.fromCall);
      if (!from.empty ())
        {
          auto it = lastSnr_.find (from);
          if (it == lastSnr_.end () || d.snr > it->second) lastSnr_[from] = d.snr;
        }
    }

  result.qsoSlots = slots_;
  return result;
}

PeriodResult MultiQsoSequencer::processLateDecode (std::vector<DecodedInput> const& decodes,
                                                   int rxPeriodParity, int64_t nowUtcSec,
                                                   std::string const& band, std::string const& mode)
{
  lateDecode_ = true;
  PeriodResult r = processPeriod (decodes, rxPeriodParity, nowUtcSec, band, mode);
  lateDecode_ = false;
  return r;
}

void MultiQsoSequencer::noteMultiTransmission (std::string const& message, int txFreqHz)
{
  DecodedInput d;
  if (!parseFt8Message (message, d) || d.kind == MessageKind::CQ) return;
  if (normalizeCall (d.fromCall) != normalizeCall (myCall_)) return;
  for (auto& s : slots_)
    {
      if (!s.isEmpty () && normalizeCall (s.call) == normalizeCall (d.toCall))
        {
          s.transmitted = true;
          s.txPendingReply = true;
          if (txFreqHz > 0) s.txFreqHz = txFreqHz;
          if (d.kind == MessageKind::Report || d.kind == MessageKind::RReport)
            {
              s.reportSent = true;
            }
          if (s.step == QsoStep::RReport && d.kind == MessageKind::RReport)
            {
              s.rReportSent = true;
            }
          if (s.step == QsoStep::RR73
              && (d.kind == MessageKind::RR73 || d.kind == MessageKind::RRR || d.kind == MessageKind::SeventyThree))
            {
              s.rr73Sent = true;
            }
          break;
        }
    }
}

void MultiQsoSequencer::appendRr73SentCompletions (PeriodResult& result, int64_t nowUtcSec,
                                                   std::string const& band, std::string const& mode)
{
  if (singleBridge_) return;
  int const slotCount = static_cast<int> (slots_.size ());
  for (int i = 0; i < slotCount; ++i)
    {
      auto& s = slots_[static_cast<size_t> (i)];
      if (s.isEmpty () || s.step != QsoStep::RR73 || !s.rr73Sent || s.logged) continue;
      if (s.rptRcvd.empty ()) continue;
      s.logged = true;
      s.timeOffUtcSec = nowUtcSec;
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
      q.txFreqHz = s.txFreqHz;
      q.timeOnUtcSec = s.timeOnUtcSec;
      q.timeOffUtcSec = nowUtcSec;
      q.newDxcc = s.neededDxcc;
      q.newBand = s.neededDxccOnBand;
      q.newCall = s.newCall;
      q.live = s.transmitted;
      result.completed.push_back (q);
      sessionWorked_.note (s.call, band, mode, nowUtcSec);
      heldLogged_.push_back (q);
      SequencerEventInfo ev;
      ev.type = "complete";
      ev.slot = i;
      ev.call = s.call;
      ev.reason = "QSO completed (RR73 sent)";
      ev.message = s.nextTxMessage;
      ev.retries = s.tries;
      ev.txParity = s.txParity;
      emitEvent (ev);
    }
}

std::vector<CompletedQso> MultiQsoSequencer::flushCompletedRr73Sent (int64_t nowUtcSec,
                                                                    std::string const& band,
                                                                    std::string const& mode)
{
  PeriodResult result;
  appendRr73SentCompletions (result, nowUtcSec, band, mode);
  return result.completed;
}

void MultiQsoSequencer::markReleasedOrigin (std::string const& call, bool live, int64_t dialFreqHz)
{
  for (auto& q : heldLogged_)
    if (normalizeCall (q.call) == normalizeCall (call))
      {
        q.live = live;
        q.dialFreqHz = dialFreqHz;
      }
}

void MultiQsoSequencer::clearSingle ()
{
  if (!slots_.empty ())
    {
      slots_[0] = QsoSlot {};
      slots_[0].index = 0;
    }
  singleTxCount_ = 0;
  singleUsed_ = false;
}

void MultiQsoSequencer::noteSingleTransmission (std::string const& call)
{
  if (maxQsos_ != 1 || slots_.empty () || slots_[0].isEmpty ()) return;
  if (normalizeCall (slots_[0].call) == normalizeCall (call))
    {
      ++singleTxCount_;
      slots_[0].tries = singleTxCount_;
      SequencerEventInfo ev;
      ev.type = "retry";
      ev.slot = 0;
      ev.call = slots_[0].call;
      ev.reason = "single QSO: transmission " + std::to_string (singleTxCount_) + "/3";
      ev.retries = singleTxCount_;
      ev.txParity = slots_[0].txParity;
      // Only report repeats; the first transmission is the initial attempt.
      if (singleTxCount_ > 1) emitEvent (ev);
    }
}

void MultiQsoSequencer::pinSingle (std::string const& call)
{
  if (maxQsos_ != 1 || slots_.empty ()) return;
  std::string const c = normalizeCall (call);
  if (c.empty ()) return;
  clearCooldown (c);   // tweaks: manual double-click at Max QSOs 1
  singleUsed_ = true;
  auto& s = slots_[0];
  if (s.isEmpty () || normalizeCall (s.call) != c)
    {
      s = QsoSlot {};
      s.call = c;
      s.step = QsoStep::Grid;
      s.tries = 0;
      singleTxCount_ = 0;
    }
  s.pinned = true;
}

SingleDecision MultiQsoSequencer::processSingle (std::vector<DecodedInput> const& decodes,
                                                 SingleQsoState const& state,
                                                 int rxPeriodParity, int64_t nowUtcSec,
                                                 std::string const& band, std::string const& mode)
{
  SingleDecision out;
  if (maxQsos_ != 1 || slots_.empty ()) return out;
  singleUsed_ = true;
  auto& s = slots_[0];
  std::string const current = normalizeCall (state.call);
  if (current.empty ())
    {
      s = QsoSlot {};
      singleTxCount_ = 0;
    }
  else
    {
      if (s.isEmpty () || normalizeCall (s.call) != current)
        {
          // Already selected outside this bridge. Treat it as the operator's QSO.
          s = QsoSlot {};
          s.call = current;
          s.step = state.step == QsoStep::Empty ? QsoStep::Grid : state.step;
          s.pinned = true;
          s.txParity = rxPeriodParity == 0 ? 1 : 0;
          singleTxCount_ = 0;
        }
      if (state.manual) s.pinned = true;
      if (state.step != QsoStep::Empty && static_cast<int> (state.step) > static_cast<int> (s.step))
        {
          // Stock sequencing already advanced. Restart the attempt count at the new step.
          QsoStep next = state.step == QsoStep::Logged ? QsoStep::RR73 : state.step;
          s.step = next;
          singleTxCount_ = 0;
        }
      if (s.step != QsoStep::Empty && s.step != QsoStep::Grid) s.partnerReplied = true;
    }

  std::vector<DecodedInput> feed = decodes;
  SingleDecision captured;
  QsoStep const beforeStep = s.step;
  auto const savedCallback = eventCb_;
  eventCb_ = [&] (SequencerEventInfo const& original) {
    SequencerEventInfo ev = original;
    if (ev.type == "pick" || ev.type == "bump")
      {
        captured.action = ev.type == "bump" ? SingleAction::Bump : SingleAction::Pick;
        captured.call = ev.call;
        captured.previous = ev.other;
        ev.reason = "single QSO: " + ev.reason;
      }
    if (savedCallback) savedCallback (ev);
  };

  // A station that advanced over the air resets the actual-transmission count.
  if (!current.empty ())
    {
      for (auto const& d : feed)
        {
          if (normalizeCall (d.fromCall) != current || normalizeCall (d.toCall) != normalizeCall (myCall_)) continue;
          bool progress = false;
          if (d.kind == MessageKind::Report && (beforeStep == QsoStep::Grid || beforeStep == QsoStep::Report))
            progress = beforeStep != QsoStep::RReport;
          else if (d.kind == MessageKind::RReport && beforeStep != QsoStep::RR73)
            progress = true;
          else if ((d.kind == MessageKind::RR73 || d.kind == MessageKind::RRR || d.kind == MessageKind::SeventyThree)
                   && beforeStep != QsoStep::RR73)
            progress = true;
          if (progress)
            {
              singleTxCount_ = 0;
              break;
            }
        }
    }

  singleBridge_ = true;
  PeriodResult res = processPeriod (feed, rxPeriodParity, nowUtcSec, band, mode);
  singleBridge_ = false;
  eventCb_ = savedCallback;

  if (!res.bumpedCalls.empty ())
    {
      for (auto const& c : res.bumpedCalls) singleCooldown_[normalizeCall (c)] = nowUtcSec + 600;
    }
  if (captured.action == SingleAction::Pick || captured.action == SingleAction::Bump)
    {
      out = captured;
      singleTxCount_ = 0;
      slots_[0].tries = 0;
      for (size_t i = 0; i < decodes.size (); ++i)
        {
          if (normalizeCall (decodes[i].fromCall) != normalizeCall (out.call)) continue;
          auto const& d = decodes[i];
          bool usable = mode_ == SequencerMode::Hunt
            ? d.kind == MessageKind::CQ
            : (normalizeCall (d.toCall) == normalizeCall (myCall_)
               && (d.kind == MessageKind::Grid || d.kind == MessageKind::Report || d.kind == MessageKind::RReport));
          if (usable)
            {
              out.decodeIndex = static_cast<int> (i);
              break;
            }
        }
    }
  else if (!res.droppedCalls.empty ())
    {
      out.action = SingleAction::Drop;
      out.previous = res.droppedCalls.front ();
      singleTxCount_ = 0;
    }
  return out;
}

} // namespace omnijt
