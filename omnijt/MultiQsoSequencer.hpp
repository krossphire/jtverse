// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// MultiQsoSequencer: pure C++17 multi-slot FT8/FT4 QSO sequencer.
// Kept Qt-free so it can be unit-tested offline and wired thinly into MainWindow.

#ifndef OMNIJT_MULTI_QSO_SEQUENCER_HPP_
#define OMNIJT_MULTI_QSO_SEQUENCER_HPP_

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

namespace omnijt {

enum class QsoStep : int {
  Empty = 0,
  Grid = 1,
  Report = 2,
  RReport = 3,
  RR73 = 4,
  Logged = 5,
};

char const * qsoStepName (QsoStep step);

enum class SequencerMode {
  Run,   // Auto CQ: answer callers calling myCall
  Hunt,  // Auto Call: answer CQing stations on the same period parity
};

enum class PriorityRule {
  NeededDxcc,
  NeededDxccOnBand,
  NewCall,
  Distance,
  Snr,
  // alpha3 additions (appended after the alpha2 rules)
  NeededCqZone,
  NeededItuZone,
  NeededGrid,
  NeededPrefix,
  NeededContinent,
  NeededState,
  LotwUser,
  SteadySnr,
  PreferCallersToMe,
  AvoidPileups,
  PotaSota,
  Favorites,
  FirstComeTiebreak,
};

// Stable ini/UI name for a rule, e.g. "NeededDxcc".
std::string priorityRuleName (PriorityRule r);
// Human label for the settings list.
std::string priorityRuleLabel (PriorityRule r);
bool priorityRuleFromName (std::string const& name, PriorityRule& out);
std::vector<PriorityRule> allPriorityRules ();

struct PriorityRuleEntry {
  PriorityRule rule;
  bool enabled;
  PriorityRuleEntry (PriorityRule r, bool e = true) : rule (r), enabled (e) {}
};

struct PriorityConfig {
  bool alwaysPrioritizeNeededDxcc = true;
  std::vector<PriorityRuleEntry> rules;

  // Upper-case callsigns. Favorites feed the Favorites rule; blocklisted
  // calls are never picked as new candidates.
  std::unordered_set<std::string> favorites;
  std::unordered_set<std::string> blocklist;

  static PriorityConfig defaults ();
  // "Name:1,Name:0,..." in priority order (alpha2 format, extended names).
  std::string serialize () const;
  // Backward compatible: unknown names and duplicates are ignored; known rules
  // missing from the string are appended with their default enabled state.
  static PriorityConfig deserialize (std::string const& s);

  bool isEnabled (PriorityRule r) const;
};

// Comma/space separated callsign list <-> set (ini storage).
std::string serializeCallList (std::unordered_set<std::string> const& calls);
std::unordered_set<std::string> deserializeCallList (std::string const& s);

enum class MessageKind {
  Unknown,
  CQ,
  Grid,
  Report,
  RReport,
  RRR,
  RR73,
  SeventyThree,
};

struct DecodedInput {
  std::string rawMessage;
  std::string toCall;
  std::string directedTarget; // e.g. "DX", "EU", "NA", "POTA"
  std::string fromCall;
  std::string grid;
  std::string report;         // e.g. "-12", "R-08", "+03"
  MessageKind kind = MessageKind::Unknown;

  int snr = -99;
  int freqHz = 1500;
  int periodParity = 0;       // 0 = even RX period, 1 = odd RX period

  // Enriched from WSJT-X AD1CCty + LogBook::match + azdist_
  std::string country;
  std::string continent;      // "NA", "EU", "AS", "AF", "OC", "SA", "AN", "UN"
  double distanceKm = 0.0;
  bool neededDxcc = false;
  bool neededDxccOnBand = false;
  bool newCall = false;
  // Worked earlier on the same UTC day, same band and mode, per the imported
  // log. A QSO on a previous UTC day is not a dupe.
  bool dupeOnBandMode = false;

  // alpha3 enrichment (filled by the Qt layer from LogBook / cty.dat /
  // LotW users / USState.db). "needed" flags are false when unknown.
  bool neededCqZone = false;
  bool neededItuZone = false;
  bool neededGrid = false;       // grid known and not worked before
  bool neededPrefix = false;     // DXCC primary prefix not worked before
  bool neededContinent = false;
  bool neededState = false;      // US stations only
  bool lotwUser = false;
  std::string prefix;            // cty.dat primary prefix
  std::string state;             // US state, if known
  bool addressedToMe = false;    // original decode was addressed to myCall
  int pileupCount = 0;           // other stations calling the same CQ station
};

struct QsoSlot {
  int index = 0;
  QsoStep step = QsoStep::Empty;
  std::string call;
  std::string grid;
  std::string country;
  std::string continent;
  double distanceKm = 0.0;
  int snr = -99;
  int freqHz = 1500;
  int txParity = 0;           // 0 = even TX period, 1 = odd TX period
  std::string rptSent;
  std::string rptRcvd;
  int tries = 0;
  bool neededDxcc = false;
  bool neededDxccOnBand = false;
  bool newCall = false;
  std::string nextTxMessage;
  int64_t timeOnUtcSec = 0;
  int64_t timeOffUtcSec = 0;

  bool isEmpty () const { return step == QsoStep::Empty; }
};

struct CompletedQso {
  std::string call;
  std::string grid;
  std::string country;
  std::string rptSent;
  std::string rptRcvd;
  std::string band;
  std::string mode;
  double distanceKm = 0.0;
  int freqHz = 0;
  int64_t timeOnUtcSec = 0;
  int64_t timeOffUtcSec = 0;

  std::string dedupeKey () const;
};

struct PeriodResult {
  std::vector<QsoSlot> qsoSlots;
  std::vector<CompletedQso> completed;
  std::vector<std::string> droppedCalls;
  std::vector<std::string> bumpedCalls;
  std::string cqMessage;
};

// Parse standard FT8/FT4 message text into DecodedInput fields (toCall,
// fromCall, directedTarget, grid, report, kind). Preserves metadata fields.
bool parseFt8Message (std::string const& messageText, DecodedInput& out);

// Check whether a directed CQ (e.g. CQ DX, CQ EU, CQ NA, CQ POTA) may be
// answered from our station's continent / country.
bool isDirectedCqAllowed (std::string const& directedTarget,
                          std::string const& myContinent,
                          std::string const& myCountry,
                          std::string const& callerContinent);

// Event reported by the sequencer through an optional callback so the
// sequencer itself stays free of Qt and of the diagnostics layer.
struct SequencerEventInfo {
  std::string type;     // "pick", "retry", "bump", "complete", "abandon"
  int slot = -1;
  std::string call;
  double score = 0.0;
  std::string reason;
  std::string message;  // would-be TX message
  int retries = 0;      // tries so far
  int txParity = 0;
};
using SequencerEventCallback = std::function<void (SequencerEventInfo const&)>;

// Format signed 2-digit FT8 SNR report, e.g. -12 -> "-12", 3 -> "+03".
std::string formatSnrReport (int snr);

class MultiQsoSequencer {
public:
  explicit MultiQsoSequencer (int maxQsos = 1);

  void setMyStation (std::string const& myCall,
                     std::string const& myGrid,
                     std::string const& myContinent = "NA",
                     std::string const& myCountry = "United States");

  void setMaxQsos (int maxQsos);
  int maxQsos () const { return maxQsos_; }

  void setMaxTries (int maxTries);
  int maxTries () const { return maxTries_; }

  void setMode (SequencerMode mode) { mode_ = mode; }
  SequencerMode mode () const { return mode_; }

  void setPriorityConfig (PriorityConfig const& cfg) { priority_ = cfg; }
  void setEventCallback (SequencerEventCallback cb) { eventCb_ = std::move (cb); }

  // Lexicographic rank keys, most significant first. Exposed for tests.
  std::vector<int64_t> rankKeys (DecodedInput const& c, size_t order = 0) const;
  PriorityConfig const& priorityConfig () const { return priority_; }

  void reset ();
  void clearSessionWorked () { sessionWorked_.clear (); }

  std::vector<QsoSlot> const& qsoSlots () const { return slots_; }

  // Score a single candidate according to priorityConfig().
  // Exposed for unit testing and timing benchmarks.
  int64_t scoreCandidate (DecodedInput const& c) const;

  // Process one RX decode period and compute next-period slot state and
  // would-be TX messages.
  // TODO(Phase 2 TX): CQ level follows Max QSOs (constant per-stream level).
  PeriodResult processPeriod (std::vector<DecodedInput> const& decodes,
                              int rxPeriodParity,
                              int64_t nowUtcSec,
                              std::string const& band,
                              std::string const& mode);

private:
  std::string myCall_;
  std::string myGrid_;
  std::string myContinent_ = "NA";
  std::string myCountry_ = "United States";

  int maxQsos_ = 1;
  int maxTries_ = 3;
  SequencerMode mode_ = SequencerMode::Run;
  PriorityConfig priority_ = PriorityConfig::defaults ();

  std::vector<QsoSlot> slots_;
  std::unordered_set<std::string> sessionWorked_; // key: CALL|BAND|MODE|YYYYMMDD (UTC)
  std::map<std::string, int> lastSnr_;            // call -> SNR in an earlier period
  SequencerEventCallback eventCb_;

  void emitEvent (SequencerEventInfo const& ev) const { if (eventCb_) eventCb_ (ev); }

  static std::string upperTrim (std::string const& s);
  static std::string stripBrackets (std::string const& s);
  static std::string makeWorkedKey (std::string const& call,
                                    std::string const& band,
                                    std::string const& mode,
                                    std::string const& utcDay = std::string ());

  bool isCallActive (std::string const& call) const;
  // True if the station was worked on this band and mode (imported log flag
  // or a QSO completed earlier in this session).
  bool isDupe (DecodedInput const& d, std::string const& from,
               std::string const& band, std::string const& mode,
               int64_t nowUtcSec) const;
  void fillSlot (QsoSlot& slot,
                 DecodedInput const& c,
                 int txParity,
                 int64_t nowUtcSec);
  int findBumpableSlot () const;
};

} // namespace omnijt

#endif // OMNIJT_MULTI_QSO_SEQUENCER_HPP_
