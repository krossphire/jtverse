// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// Offline tests for the alpha3 priority rules, PriorityRules serialization
// compatibility, blocklist/favorites, and sequencer diagnostic events.

#include "jtverse/src/MultiQsoSequencer.hpp"

#include <cstdlib>
#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

using namespace omnijt;

namespace {

int g_passed = 0;
int g_failed = 0;

void check (bool cond, std::string const& desc)
{
  if (cond) { ++g_passed; std::cout << "  [PASS] " << desc << "\n"; }
  else { ++g_failed; std::cout << "  [FAIL] " << desc << "\n"; }
}

DecodedInput mk (std::string const& msg, int snr = -10, double dist = 1000.0)
{
  DecodedInput d;
  parseFt8Message (msg, d);
  d.snr = snr;
  d.distanceKm = dist;
  d.country = "X";
  d.continent = "NA";
  d.newCall = false;
  return d;
}

// Only the named rule enabled.
PriorityConfig only (PriorityRule r)
{
  PriorityConfig c = PriorityConfig::defaults ();
  c.alwaysPrioritizeNeededDxcc = false;
  for (auto& e : c.rules) e.enabled = (e.rule == r);
  return c;
}

std::vector<std::string> calls (PeriodResult const& r)
{
  std::vector<std::string> out;
  for (auto const& s : r.qsoSlots) out.push_back (s.call);
  return out;
}

// Run one period in Run mode with 3 slots and return slot calls.
std::vector<std::string> runOnce (PriorityConfig const& cfg, std::vector<DecodedInput> const& in,
                                  MultiQsoSequencer * reuse = nullptr)
{
  MultiQsoSequencer local (3);
  MultiQsoSequencer& seq = reuse ? *reuse : local;
  seq.setMyStation ("K5PO", "EM26", "NA", "United States");
  seq.setMode (SequencerMode::Run);
  seq.setPriorityConfig (cfg);
  return calls (seq.processPeriod (in, 0, 1735490000, "20m", "FT8"));
}

std::string join (std::vector<std::string> const& v)
{
  std::string s;
  for (auto const& x : v) { if (!s.empty ()) s += ","; s += x; }
  return s;
}

} // namespace

int main ()
{
  std::cout << "=== JTverse 0.1.0-alpha3 priority rules / settings tests ===\n\n";

  std::cout << "Serialization\n";
  {
    auto d = PriorityConfig::defaults ();
    check (d.rules.size () == 18, "defaults contain 18 rules");
    std::string const alpha2 = "NeededDxcc:1,NeededDxccOnBand:1,NewCall:1,Distance:1,Snr:1";
    auto a = PriorityConfig::deserialize (alpha2);
    check (a.rules.size () == 18, "alpha2 string expands to 18 rules");
    bool head = a.rules.size () >= 5
      && a.rules[0].rule == PriorityRule::NeededDxcc && a.rules[1].rule == PriorityRule::NeededDxccOnBand
      && a.rules[2].rule == PriorityRule::NewCall && a.rules[3].rule == PriorityRule::Distance
      && a.rules[4].rule == PriorityRule::Snr;
    check (head, "alpha2 order preserved at the top");
    bool appendedOk = true;
    for (size_t i = 5; i < a.rules.size (); ++i)
      {
        bool const want = (a.rules[i].rule == PriorityRule::LotwUser);
        if (a.rules[i].enabled != want) appendedOk = false;
      }
    check (appendedOk, "appended rules disabled except LotwUser");
    check (a.serialize ().rfind (alpha2, 0) == 0, "re-serialized string starts with the alpha2 string");

    auto b = PriorityConfig::deserialize ("Snr:0, Bogus:1 ,distance:1,Snr:1,NeededDxcc");
    check (b.rules[0].rule == PriorityRule::Snr && !b.rules[0].enabled, "unknown names ignored; first Snr:0 kept");
    check (b.rules[1].rule == PriorityRule::Distance && b.rules[1].enabled, "whitespace tolerated, order kept");
    check (b.rules[2].rule == PriorityRule::NeededDxcc && b.rules[2].enabled, "name without :flag means enabled");
    int snrCount = 0;
    for (auto const& e : b.rules) if (e.rule == PriorityRule::Snr) ++snrCount;
    check (snrCount == 1 && b.rules.size () == 18, "duplicates dropped, missing rules appended");

    auto c = PriorityConfig::deserialize ("Nope:1,AlsoNope:0");
    check (c.serialize () == d.serialize (), "string of only unknown names yields defaults");
    check (PriorityConfig::deserialize ("").serialize () == d.serialize (), "empty string yields defaults");

    auto rt = PriorityConfig::deserialize (b.serialize ());
    check (rt.serialize () == b.serialize (), "serialize/deserialize round trip");

    auto lst = deserializeCallList (" k1abc, W1AW;dl1xyz\nJA1AAA ");
    check (lst.size () == 4 && lst.count ("K1ABC") && lst.count ("JA1AAA"), "call list parsing upper-cases and splits");
    check (serializeCallList (lst) == "DL1XYZ,JA1AAA,K1ABC,W1AW", "call list serializes sorted");
  }

  std::cout << "\nRule scoring (Run mode, 3 slots)\n";
  {
    auto a = mk ("K5PO W1AAA FN31"); a.neededCqZone = false;
    auto b = mk ("K5PO W2BBB FN31"); b.neededCqZone = true;
    auto r = runOnce (only (PriorityRule::NeededCqZone), {a, b});
    check (r[0] == "W2BBB", "NeededCqZone ranks needed CQ zone first");
  }
  {
    auto a = mk ("K5PO W1AAA FN31");
    auto b = mk ("K5PO W2BBB FN31"); b.neededItuZone = true;
    check (runOnce (only (PriorityRule::NeededItuZone), {a, b})[0] == "W2BBB", "NeededItuZone");
  }
  {
    auto a = mk ("K5PO W1AAA FN31");
    auto b = mk ("K5PO W2BBB FN31"); b.neededGrid = true;
    check (runOnce (only (PriorityRule::NeededGrid), {a, b})[0] == "W2BBB", "NeededGrid");
  }
  {
    auto a = mk ("K5PO W1AAA FN31");
    auto b = mk ("K5PO W2BBB FN31"); b.neededPrefix = true;
    check (runOnce (only (PriorityRule::NeededPrefix), {a, b})[0] == "W2BBB", "NeededPrefix");
  }
  {
    auto a = mk ("K5PO W1AAA FN31");
    auto b = mk ("K5PO W2BBB FN31"); b.neededContinent = true;
    check (runOnce (only (PriorityRule::NeededContinent), {a, b})[0] == "W2BBB", "NeededContinent");
  }
  {
    auto a = mk ("K5PO W1AAA FN31");
    auto b = mk ("K5PO W2BBB FN31"); b.neededState = true;
    check (runOnce (only (PriorityRule::NeededState), {a, b})[0] == "W2BBB", "NeededState");
  }
  {
    auto a = mk ("K5PO W1AAA FN31");
    auto b = mk ("K5PO W2BBB FN31"); b.lotwUser = true;
    check (runOnce (only (PriorityRule::LotwUser), {a, b})[0] == "W2BBB", "LotwUser");
  }
  {
    auto a = mk ("K5PO W1AAA FN31", -10, 1000);
    auto b = mk ("K5PO W2BBB FN31", -10, 9000);
    check (runOnce (only (PriorityRule::Distance), {a, b})[0] == "W2BBB", "Distance furthest first");
  }
  {
    auto a = mk ("K5PO W1AAA FN31", -20);
    auto b = mk ("K5PO W2BBB FN31", -3);
    check (runOnce (only (PriorityRule::Snr), {a, b})[0] == "W2BBB", "Snr strongest first");
  }
  {
    auto cfg = only (PriorityRule::PotaSota);
    auto a = mk ("K5PO W1AAA FN31");
    auto b = mk ("K5PO W2BBB FN31"); b.directedTarget = "POTA";
    check (runOnce (cfg, {a, b})[0] == "W2BBB", "PotaSota prefers CQ POTA");
  }
  {
    auto cfg = only (PriorityRule::Favorites);
    cfg.favorites.insert ("W2BBB");
    auto a = mk ("K5PO W1AAA FN31");
    auto b = mk ("K5PO W2BBB FN31");
    check (runOnce (cfg, {a, b})[0] == "W2BBB", "Favorites prefers listed call");
  }
  {
    auto cfg = only (PriorityRule::PreferCallersToMe);
    auto a = mk ("K5PO W1AAA FN31"); a.toCall = "CQ";
    auto b = mk ("K5PO W2BBB FN31"); b.addressedToMe = true;
    // Run mode only considers calls to me, so mark 'a' as addressed elsewhere via flag only.
    a.addressedToMe = false;
    MultiQsoSequencer seq (3);
    seq.setPriorityConfig (cfg);
    auto ka = seq.rankKeys (a, 0);
    auto kb = seq.rankKeys (b, 1);
    check (kb > ka, "PreferCallersToMe ranks a station calling me higher");
  }
  {
    auto cfg = only (PriorityRule::AvoidPileups);
    auto a = mk ("CQ W1AAA FN31"); a.pileupCount = 5;
    auto b = mk ("CQ W2BBB FN31"); b.pileupCount = 0;
    MultiQsoSequencer seq (3);
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMode (SequencerMode::Hunt);
    seq.setPriorityConfig (cfg);
    auto r = calls (seq.processPeriod ({a, b}, 0, 1735490000, "20m", "FT8"));
    check (r[0] == "W2BBB", "AvoidPileups prefers the CQ with fewer callers");
  }
  {
    // SteadySnr: period 1 hears both; period 2 W1AAA steady, W2BBB jumps 10 dB.
    auto cfg = only (PriorityRule::SteadySnr);
    MultiQsoSequencer seq (3);
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMode (SequencerMode::Run);
    seq.setPriorityConfig (cfg);
    seq.processPeriod ({mk ("W9ZZZ K1QQQ FN31", -10)}, 0, 1735490000, "20m", "FT8");
    // seed history without occupying slots: use decodes not addressed to me
    MultiQsoSequencer s2 (3);
    s2.setMyStation ("K5PO", "EM26", "NA", "United States");
    s2.setMode (SequencerMode::Hunt);
    s2.setPriorityConfig (cfg);
    s2.processPeriod ({mk ("CQ W1AAA FN31", -10), mk ("CQ W2BBB FN31", -10)}, 0, 1735490000, "20m", "FT8");
    s2.reset ();
    s2.setMode (SequencerMode::Run);
    auto r = calls (s2.processPeriod ({mk ("K5PO W2BBB FN31", -20), mk ("K5PO W1AAA FN31", -12)}, 0, 1735490030, "20m", "FT8"));
    check (r[0] == "W1AAA", "SteadySnr prefers the station whose SNR stayed within 3 dB");
  }
  {
    auto cfg = only (PriorityRule::FirstComeTiebreak);
    auto a = mk ("K5PO W1AAA FN31");
    auto b = mk ("K5PO W2BBB FN31");
    check (runOnce (cfg, {a, b})[0] == "W1AAA", "FirstComeTiebreak enabled: first decoded wins tie");
    for (auto& e : cfg.rules) if (e.rule == PriorityRule::FirstComeTiebreak) e.enabled = false;
    check (runOnce (cfg, {a, b})[0] == "W1AAA", "FirstComeTiebreak disabled: still first decoded wins (alpha2 behavior)");
    // Enabled and placed above Distance: decode order beats distance.
    PriorityConfig c2 = only (PriorityRule::Distance);
    auto far = mk ("K5PO W1AAA FN31", -10, 12000);
    auto near = mk ("K5PO W2BBB FN31", -10, 500);
    check (runOnce (c2, {far, near})[0] == "W1AAA", "Distance alone: furthest first");
    c2.rules.insert (c2.rules.begin (), {PriorityRule::FirstComeTiebreak, true});
    check (runOnce (c2, {near, far})[0] == "W2BBB", "FirstComeTiebreak enabled above Distance: first decoded wins");
  }
  {
    // Rule order matters: Distance above Snr vs Snr above Distance.
    auto far_weak = mk ("K5PO W1AAA FN31", -22, 12000);
    auto near_strong = mk ("K5PO W2BBB FN31", -2, 500);
    auto cfg = PriorityConfig::defaults ();
    cfg.alwaysPrioritizeNeededDxcc = false;
    for (auto& e : cfg.rules) e.enabled = (e.rule == PriorityRule::Distance || e.rule == PriorityRule::Snr);
    check (runOnce (cfg, {far_weak, near_strong})[0] == "W1AAA", "default order: Distance beats Snr");
    std::vector<PriorityRuleEntry> re;
    re.push_back ({PriorityRule::Snr, true});
    re.push_back ({PriorityRule::Distance, true});
    for (auto const& e : cfg.rules) if (e.rule != PriorityRule::Snr && e.rule != PriorityRule::Distance) re.push_back ({e.rule, false});
    cfg.rules = re;
    check (runOnce (cfg, {far_weak, near_strong})[0] == "W2BBB", "reordered: Snr above Distance wins");
  }
  {
    // Many enabled rules: lexicographic ranking must not lose low-order rules.
    auto cfg = PriorityConfig::defaults ();
    cfg.alwaysPrioritizeNeededDxcc = false;
    for (auto& e : cfg.rules) e.enabled = true;
    // Move Favorites to the end, just before FirstComeTiebreak.
    std::vector<PriorityRuleEntry> re;
    for (auto const& e : cfg.rules) if (e.rule != PriorityRule::Favorites) re.push_back (e);
    re.insert (re.end () - 1, {PriorityRule::Favorites, true});
    cfg.rules = re;
    cfg.favorites.insert ("W3CCC");
    auto r = runOnce (cfg, {mk ("K5PO W1AAA FN31"), mk ("K5PO W2BBB FN31"), mk ("K5PO W3CCC FN31")});
    check (r[0] == "W3CCC", "all 18 rules enabled: low-order Favorites still decides the tie");
  }
  {
    auto cfg = PriorityConfig::defaults ();
    cfg.blocklist.insert ("W1AAA");
    auto r = runOnce (cfg, {mk ("K5PO W1AAA FN31", -1, 15000), mk ("K5PO W2BBB FN31")});
    check (r[0] == "W2BBB" && r[1].empty (), "blocklisted call is never picked");
  }
  {
    // Always prioritize needed DXCC overrides rule order.
    auto cfg = PriorityConfig::defaults ();
    auto a = mk ("K5PO W1AAA FN31", -1, 15000);
    auto b = mk ("K5PO P5BBB PM29", -20, 1000); b.neededDxcc = true;
    check (runOnce (cfg, {a, b})[0] == "P5BBB", "AlwaysPrioritizeNeededDXCC puts needed DXCC first");
  }

  std::cout << "\nDiagnostic events\n";
  {
    MultiQsoSequencer seq (1);
    seq.setMyStation ("K5PO", "EM26", "NA", "United States");
    seq.setMode (SequencerMode::Run);
    std::vector<std::string> types;
    std::vector<std::string> reasons;
    seq.setEventCallback ([&] (SequencerEventInfo const& ev) { types.push_back (ev.type + ":" + ev.call); reasons.push_back (ev.reason); });
    seq.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, 1735490000, "20m", "FT8");   // pick, try 1
    seq.processPeriod ({}, 0, 1735490030, "20m", "FT8");                         // retry 2
    seq.processPeriod ({}, 0, 1735490060, "20m", "FT8");                         // retry 3
    seq.processPeriod ({}, 0, 1735490090, "20m", "FT8");                         // abandon
    std::string t = join (types);
    check (t == "pick:W1AAA,retry:W1AAA,retry:W1AAA,abandon:W1AAA", "pick, retry, retry, abandon events: " + t);

    types.clear ();
    MultiQsoSequencer s2 (1);
    s2.setMyStation ("K5PO", "EM26", "NA", "United States");
    s2.setMode (SequencerMode::Run);
    s2.setEventCallback ([&] (SequencerEventInfo const& ev) { types.push_back (ev.type + ":" + ev.call); });
    s2.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, 1735490000, "20m", "FT8");
    s2.processPeriod ({mk ("K5PO W1AAA -10")}, 0, 1735490030, "20m", "FT8");
    s2.processPeriod ({mk ("K5PO W1AAA RR73")}, 0, 1735490060, "20m", "FT8");
    t = join (types);
    check (t == "pick:W1AAA,complete:W1AAA", "complete event: " + t);

    types.clear (); reasons.clear ();
    MultiQsoSequencer s3 (1);
    s3.setMyStation ("K5PO", "EM26", "NA", "United States");
    s3.setMode (SequencerMode::Run);
    s3.setEventCallback ([&] (SequencerEventInfo const& ev) { types.push_back (ev.type + ":" + ev.call); reasons.push_back (ev.reason); });
    s3.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, 1735490000, "20m", "FT8");
    auto rare = mk ("K5PO P5BBB PM29"); rare.neededDxcc = true;
    s3.processPeriod ({rare}, 0, 1735490030, "20m", "FT8");
    t = join (types);
    // alpha11: W1AAA called us and was answered with a report; kept through its tries.
    check (t.find ("bump:") == std::string::npos && t.find ("pick:W1AAA") == 0, "no bump of a caller we answered with a report: " + t);
    check (s3.qsoSlots ()[0].call == "W1AAA", "W1AAA kept after needed DXCC called");
  }

  std::cout << "\nDupe gate (same call, band, mode, UTC day)\n";
  {
    // 2026-12-29 23:59:00 UTC = 1798588740? compute explicitly below.
    auto utc = [] (int y, int mo, int d, int h, int mi) -> int64_t {
      // days from civil (Howard Hinnant), UTC
      y -= mo <= 2;
      int64_t const era = (y >= 0 ? y : y - 399) / 400;
      int64_t const yoe = y - era * 400;
      int64_t const doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
      int64_t const doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
      int64_t const days = era * 146097 + doe - 719468;
      return days * 86400 + h * 3600 + mi * 60;
    };
    int64_t const beforeMidnight = utc (2026, 12, 29, 23, 58);
    int64_t const afterMidnight = utc (2026, 12, 30, 0, 3);

    auto completeOne = [] (MultiQsoSequencer& seq, std::string const& call, int64_t t, std::string const& band) {
      seq.processPeriod ({mk ("K5PO " + call + " FN31")}, 0, t, band, "FT8");
      seq.processPeriod ({mk ("K5PO " + call + " -10")}, 0, t + 30, band, "FT8");
      return seq.processPeriod ({mk ("K5PO " + call + " RR73")}, 0, t + 60, band, "FT8");
    };
    auto setup = [] (MultiQsoSequencer& seq) {
      seq.setMyStation ("K5PO", "EM26", "NA", "United States");
      seq.setMode (SequencerMode::Run);
    };

    // Run: completed this session, same call answers again the same UTC day -> not picked.
    {
      MultiQsoSequencer seq (2);
      setup (seq);
      auto rc = completeOne (seq, "W1AAA", beforeMidnight - 600, "20m");
      check (rc.completed.size () == 1 && rc.completed[0].call == "W1AAA", "Run: W1AAA completed this session");
      auto r = seq.processPeriod ({mk ("K5PO W1AAA FN31", -1, 15000), mk ("K5PO W2BBB FN31")}, 0, beforeMidnight, "20m", "FT8");
      auto c = calls (r);
      check (std::find (c.begin (), c.end (), "W1AAA") == c.end (), "Run: session dupe W1AAA not picked again the same UTC day");
      check (c[0] == "W2BBB" || c[1] == "W2BBB", "Run: other caller W2BBB still picked");
    }
    // alpha4: rolling window replaces the UTC day. Worked 23:48, checked 00:03 next day = 15 min later -> still a dupe.
    {
      MultiQsoSequencer seq (2);
      setup (seq);
      completeOne (seq, "W1AAA", beforeMidnight - 600, "20m");
      auto r = seq.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, afterMidnight, "20m", "FT8");
      check (calls (r)[0].empty (), "Run: W1AAA worked 15 min before UTC midnight is still a dupe after midnight (rolling 24 h)");
    }
    // Run: same call same day but different band is not a dupe.
    {
      MultiQsoSequencer seq (2);
      setup (seq);
      completeOne (seq, "W1AAA", beforeMidnight - 600, "20m");
      auto r = seq.processPeriod ({mk ("K5PO W1AAA FN31")}, 0, beforeMidnight, "40m", "FT8");
      check (calls (r)[0] == "W1AAA", "Run: W1AAA worked on 20m is not a dupe on 40m");
    }
    // Run: imported-log dupe today is skipped even when it is a needed DXCC, and cannot bump in.
    {
      MultiQsoSequencer seq (1);
      setup (seq);
      seq.processPeriod ({mk ("K5PO W2BBB FN31")}, 0, beforeMidnight - 300, "20m", "FT8");
      auto dupe = mk ("K5PO P5DUP PM29", -1, 15000); dupe.neededDxcc = true; dupe.dupeOnBandMode = true;
      auto r = seq.processPeriod ({dupe}, 0, beforeMidnight, "20m", "FT8");
      check (calls (r)[0] == "W2BBB" && r.bumpedCalls.empty (), "Run: needed-DXCC dupe cannot bump a slot in progress");
      MultiQsoSequencer s2 (1);
      setup (s2);
      auto r2 = s2.processPeriod ({dupe, mk ("K5PO W3CCC FN31")}, 0, beforeMidnight, "20m", "FT8");
      check (calls (r2)[0] == "W3CCC", "Run: needed-DXCC dupe is not picked into an empty slot");
    }
    // Hunt: imported-log dupe (worked today) skipped; CQ from a station worked yesterday is allowed.
    {
      MultiQsoSequencer seq (2);
      seq.setMyStation ("K5PO", "EM26", "NA", "United States");
      seq.setMode (SequencerMode::Hunt);
      auto d1 = mk ("CQ W1AAA FN31", -1, 15000); d1.dupeOnBandMode = true;
      auto d2 = mk ("CQ W2BBB FN31");   // worked on a previous UTC day: flag false
      auto r = seq.processPeriod ({d1, d2}, 0, beforeMidnight, "20m", "FT8");
      auto c = calls (r);
      check (std::find (c.begin (), c.end (), "W1AAA") == c.end (), "Hunt: log dupe within the window skipped");
      check (c[0] == "W2BBB", "Hunt: station worked on a previous UTC day is allowed");
    }
    // Hunt: session completion counts immediately.
    {
      MultiQsoSequencer seq (1);
      seq.setMyStation ("K5PO", "EM26", "NA", "United States");
      seq.setMode (SequencerMode::Hunt);
      seq.processPeriod ({mk ("CQ W1AAA FN31")}, 0, beforeMidnight - 600, "20m", "FT8");
      seq.processPeriod ({mk ("K5PO W1AAA -10")}, 0, beforeMidnight - 570, "20m", "FT8");
      seq.processPeriod ({mk ("K5PO W1AAA RR73")}, 0, beforeMidnight - 540, "20m", "FT8");
      auto r = seq.processPeriod ({mk ("CQ W1AAA FN31")}, 0, beforeMidnight, "20m", "FT8");
      check (calls (r)[0].empty (), "Hunt: station completed this session not picked again the same UTC day");
      auto r2 = seq.processPeriod ({mk ("CQ W1AAA FN31")}, 0, afterMidnight, "20m", "FT8");
      check (calls (r2)[0].empty (), "Hunt: station worked 15 min before UTC midnight still a dupe after midnight (rolling 24 h)");
    }
  }

  std::cout << "\nSummary: " << g_passed << " passed, " << g_failed << " failed\n";
  return g_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
