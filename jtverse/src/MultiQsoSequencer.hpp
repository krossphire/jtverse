// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// MultiQsoSequencer: pure C++17 multi-slot FT8/FT4 QSO sequencer.
// Kept Qt-free so it can be unit-tested offline and wired thinly into MainWindow.

#ifndef OMNIJT_MULTI_QSO_SEQUENCER_HPP_
#define OMNIJT_MULTI_QSO_SEQUENCER_HPP_

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>

#include "jtverse/src/DuplicateRules.hpp"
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
  bool prioritizeCallers = true;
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
  // alpha4: latest time this station was worked on this band and mode per the
  // imported log (-1 = never). The sequencer applies the dupe window itself.
  int64_t logLastWorkedUtcSec = -1;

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
  int txFreqHz = 0;           // actual TX audio offset (nominal-dial relative) when transmitted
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

  // alpha4 manual click-to-add
  bool pinned = false;      // placed by the operator; never auto-bumped
  bool paused = false;      // right-click Pause: holds the slot, no retry counting
  bool manualDupe = false;  // operator confirmed a dupe with a second double-click
  bool transmitted = false; // at least one on-air transmission for this slot
  bool txPendingReply = false; // G2: transmitted since last own-cycle retry check
  bool fresh = false;       // promoted between decode periods; don't count a retry yet
  bool reportSent = false;  // we actually transmitted report or R+report to this station
  bool rr73Sent = false;    // alpha12: we transmitted RR73/RRR/73 to this station
  bool rReportSent = false; // alpha12: we transmitted R+report to this station
  bool logged = false;      // alpha12: already logged (slot may stay for courtesy RR73)
  bool partnerReplied = false; // alpha14: true once partner sent us anything addressed to us
  uint64_t generation = 0;     // alpha14: fill generation for Max QSOs 1 drain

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
  int txFreqHz = 0;         // actual TX offset (nominal-dial relative) of this QSO stream
  int64_t timeOnUtcSec = 0;
  int64_t timeOffUtcSec = 0;
  // alpha4 Recent row badges
  bool newDxcc = false;
  bool newBand = false;
  bool newCall = false;
  bool live = false;        // on-air QSO: write to the real log
  int64_t dialFreqHz = 0;   // dial frequency when the QSO completed

  std::string dedupeKey () const;
};

enum class ManualAddStatus {
  Added,        // placed in an empty slot
  Replaced,     // replaced a least-advanced automatic pre-report slot
  QueuedNext,   // all slots busy: waiting in the Next spot
  CycleWait,    // other TX cycle while slots are active: waiting in Next
  AlreadyActive,// already in a slot or in Next
  Invalid,
};

struct ManualAddResult {
  ManualAddStatus status = ManualAddStatus::Invalid;
  int slot = -1;
  std::string replacedCall;
};

struct PeriodResult {
  std::vector<QsoSlot> qsoSlots;
  std::vector<CompletedQso> completed;
  // alpha4: QSOs whose Logged card was shown for one period and that now move
  // into the Recent row (slot freed).
  std::vector<CompletedQso> released;
  std::vector<std::string> droppedCalls;
  std::vector<std::string> bumpedCalls;
  std::string cqMessage;
  bool wrapUpDone = false;
  std::vector<std::string> callerBumpNotices;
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
  std::string type;     // "pick", "retry", "bump", "complete", "abandon",
                        // alpha4: "manual", "replace", "next", "cycle", "drop", "pause", "resume", "promoted"
  std::string other;    // alpha4: the other call involved (bumped/replaced), if any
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

// alpha8: state of the stock single-QSO interface (Max QSOs = 1).
struct SingleQsoState {
  std::string call;                 // current stock DX call; empty when idle
  bool manual = false;              // operator chose this station
  QsoStep step = QsoStep::Empty;    // stock progress, read only
};

enum class SingleAction { None, Pick, Bump, Drop };

struct SingleDecision {
  SingleAction action = SingleAction::None;
  std::string call;
  std::string previous;
  int decodeIndex = -1;             // index into the decodes passed in
};

class MultiQsoSequencer {
public:
  explicit MultiQsoSequencer (int maxQsos = 1);

  void setMyStation (std::string const& myCall,
                     std::string const& myGrid,
                     std::string const& myContinent = "NA",
                     std::string const& myCountry = "United States");

  void setMaxQsos (int maxQsos);
  int maxQsos () const { return maxQsos_; }
  // G4: true if any slot (including extra draining slots above maxQsos_) is active.
  bool hasActiveSlots () const;
  void pruneExtraSlots ();
  bool hasDrainingSlots () const;
  // alpha10 review: Max QSOs, or the slot count while extra slots above a lowered
  // limit are still draining. Use for TX stream caps, the TX gate and path choice.
  int effectiveMaxQsos () const
  {
    return std::max (maxQsos_, static_cast<int> (slots_.size ()));
  }
  // True while the multi-QSO path owns sequencing: Max QSOs 2-3, or draining after lowering to 1.
  bool multiQsoPathActive () const { return effectiveMaxQsos () > 1; }

  void setMaxTries (int maxTries);
  int maxTries () const { return maxTries_; }

  void setMode (SequencerMode mode) { mode_ = mode; }
  SequencerMode mode () const { return mode_; }

  void setPriorityConfig (PriorityConfig const& cfg) { priority_ = cfg; }
  void setEventCallback (SequencerEventCallback cb) { eventCb_ = std::move (cb); }

  // Lexicographic rank keys, most significant first. Exposed for tests.
  std::vector<int64_t> rankKeys (DecodedInput const& c, size_t order = 0) const;
  PriorityConfig const& priorityConfig () const { return priority_; }

  // alpha4: dupe window in days (1, 2, 3, 7, 30, 60, 90, 365; 0 = anytime in log).
  // tweaks: cool-down for stations automation abandoned after max tries with no
  // answer, in minutes (0 = Off, 5, 10, 15, 30). Default 10. Automation (Auto
  // Call, Auto CQ answers, caller picks) does not pick that exact call again on
  // the same band and mode until it expires. A manual pick clears it.
  void setAbandonCooldownMinutes (int minutes) { abandonCooldownMin_ = sanitizeCooldownMinutes (minutes); }
  int abandonCooldownMinutes () const { return abandonCooldownMin_; }
  bool isCoolingDown (std::string const& call, int64_t nowUtcSec) const;
  void clearCooldown (std::string const& call);
  void clearAllCooldowns () { abandonCooldown_.clear (); singleCooldown_.clear (); }

  void setDupeWindowDays (int days) { dupeWindowDays_ = sanitizeDupeWindowDays (days); }
  int dupeWindowDays () const { return dupeWindowDays_; }
  // Latest time this station was worked on band/mode in this session, or -1.
  int64_t sessionLastWorked (std::string const& call, std::string const& band, std::string const& mode) const;
  // A QSO logged through the stock single-QSO Log QSO path.
  void noteSessionWorked (std::string const& call, std::string const& band, std::string const& mode, int64_t utcSec)
  {
    if (utcSec >= 0) sessionWorked_.note (call, band, mode, utcSec);
  }
  // POTA: remember the most recent CQ heard from each station.
  void noteCq (DecodedInput const& d);
  // True if this message is a CQ POTA, or (for other messages) the station's
  // most recent CQ was CQ POTA.
  bool isPotaStation (DecodedInput const& d) const;
  // Shared automation dupe decision for a given latest worked time.
  bool autoDupe (DecodedInput const& d, int64_t lastWorkedUtcSec, int64_t nowUtcSec) const;
  // Manual double-click: fixed 24 h window; POTA stations never arm.
  bool manualNeedsDupeArm (DecodedInput const& d, int64_t lastWorkedUtcSec, int64_t nowUtcSec) const;
  // Session-side dupe test using the configured window.
  bool isSessionDupe (std::string const& call, std::string const& band, std::string const& mode, int64_t nowUtcSec) const;

  // alpha4 manual click-to-add (Max QSOs > 1). rxPeriodParity is the parity of
  // the period the decode was heard in. preferredSlot >= 0 targets that card
  // (drag onto a card). dupeConfirmed is true after the second double-click.
  ManualAddResult manualAdd (DecodedInput const& d, int rxPeriodParity, int64_t nowUtcSec,
                             std::string const& band, std::string const& mode,
                             int preferredSlot = -1, bool dupeConfirmed = false);
  bool dropSlot (int index);
  // Right-click drop: clear this slot and immediately fill free slots.
  bool dropAndBackfill (int index, int64_t nowUtcSec, PeriodResult * released = nullptr);
  // alpha12: "Log and Move On" — enabled once both reports have been exchanged.
  static bool canLogAndMoveOn (QsoSlot const& s);
  bool logAndMoveOn (int index, int64_t nowUtcSec,
                     std::string const& band, std::string const& mode,
                     CompletedQso * outQso, PeriodResult * released = nullptr);
  // alpha12: log any QSO whose RR73/RRR/73 has already gone out, without waiting
  // for the next decode period. Safe to call more than once; already-logged slots are skipped.
  std::vector<CompletedQso> flushCompletedRr73Sent (int64_t nowUtcSec,
                                                    std::string const& band, std::string const& mode);
  // alpha12: clear active slots, Next queue and waiting callers on band/mode/dial QSY.
  // Completed RR73-sent QSOs are returned so the caller can log them; unfinished QSOs are not logged.
  // sessionWorked_ is preserved so completed QSOs stay dupes.
  // alpha14 item 3: Wrap Up mode. Drops cold (unreplied) slots, stops new picks,
  // lets replied slots finish normally, then signals wrapUpDone.
  // activateWrapUp() returns true if no live slots remain (finished immediately).
  bool activateWrapUp (bool singleMode = false);
  void cancelWrapUp ();
  bool wrapUpActive () const { return wrapUp_; }

    std::vector<CompletedQso> clearActiveForQsy (int64_t nowUtcSec,
                                               std::string const& band, std::string const& mode);
  // Log QSO completed through the stock dialog. Does not create another log entry.
  bool noteExternalLog (std::string const& call, std::string const& band, std::string const& mode,
                        int64_t nowUtcSec, PeriodResult * released = nullptr);
  void setOperatorManual (bool manual) { operatorManual_ = manual; }
  PeriodResult processLateDecode (std::vector<DecodedInput> const& decodes, int rxPeriodParity,
                                  int64_t nowUtcSec, std::string const& band, std::string const& mode);
  bool hasMultiQsoWork () const;
  void noteMultiTransmission (std::string const& message, int txFreqHz = 0);
  void markReleasedOrigin (std::string const& call, bool live, int64_t dialFreqHz);
  std::vector<CompletedQso> const& heldLoggedQsos () const { return heldLogged_; }
  std::vector<std::string> waitingCalls () const;
  bool togglePauseSlot (int index);
  bool hasNext () const { return hasNext_ || !waitingCallers_.empty (); }
  std::string nextCall () const;
  bool nextWaitingForCycle () const;
  int nextTxParity () const;
  void clearNext ();
  // TX parity the strip is locked to, or -1 if no slot is active.
  int lockedTxParity () const;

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

  // alpha8: use this sequencer only to choose the next station for the stock
  // single-QSO UI. Stock WSJT-Z still generates and sequences Tx1-Tx5.
  SingleDecision processSingle (std::vector<DecodedInput> const& decodes, SingleQsoState const& state,
                                int rxPeriodParity, int64_t nowUtcSec,
                                std::string const& band, std::string const& mode);
  void noteSingleTransmission (std::string const& call);
  void pinSingle (std::string const& call);
  void clearSingle ();

private:
  bool singleBridge_ = false;
  bool singleUsed_ = false;
  int singleTxCount_ = 0;
  std::map<std::string, int64_t> singleCooldown_; // abandoned/bumped call -> retry allowed after
  std::string myCall_;
  std::string myGrid_;
  std::string myContinent_ = "NA";
  std::string myCountry_ = "United States";

  int maxQsos_ = 1;
  int maxTries_ = 3;
  SequencerMode mode_ = SequencerMode::Run;
  PriorityConfig priority_ = PriorityConfig::defaults ();

  std::vector<QsoSlot> slots_;
  WorkedIndex sessionWorked_; // alpha4: base CALL|BAND|MODE -> last worked UTC (rolling window)
  int dupeWindowDays_ = 30;
  int abandonCooldownMin_ = 10;
  std::map<std::string, int64_t> abandonCooldown_; // exact call -> retry allowed after (UTC s)
  std::string cooldownBand_, cooldownMode_;
  void noteAbandoned (std::string const& call, int64_t nowUtcSec);
  void syncCooldownContext (std::string const& band, std::string const& mode);
  std::map<std::string, bool> lastCqPota_; // exact call -> most recent CQ was CQ POTA
  struct NextPick {
    DecodedInput input;
    std::string call;
    int txParity = 0;
    bool dupeConfirmed = false;
    bool cycleWait = false;
    std::string band;
    std::string mode;
  };
  NextPick nextStorage_; bool hasNext_ = false;
  std::vector<NextPick> moreNext_;
  struct WaitingCaller {
    DecodedInput input;
    int txParity = 0;
    int64_t lastHeard = 0;
  };
  std::vector<WaitingCaller> waitingCallers_;
  std::string queueBand_, queueMode_;
  bool operatorManual_ = false;
  bool lateDecode_ = false;
  bool wrapUp_ = false;
  uint64_t slotGen_ = 0;
  uint64_t drainCutoffGen_ = 0;
  void popNext (int index);
  void pruneCallers (int64_t nowUtcSec);
  int bestCaller (int64_t nowUtcSec) const;
  void backfill (int64_t nowUtcSec, int preferredSlot = -1);
  void rememberCallers (std::vector<DecodedInput> const& decodes, int rxPeriodParity, int64_t nowUtcSec);
  void setQueueContext (std::string const& band, std::string const& mode);
  std::vector<CompletedQso> heldLogged_;  // completed, still shown as Logged for one period
  std::map<std::string, int> lastSnr_;            // call -> SNR in an earlier period
  SequencerEventCallback eventCb_;

  void emitEvent (SequencerEventInfo const& ev) const { if (eventCb_) eventCb_ (ev); }
  void appendRr73SentCompletions (PeriodResult& result, int64_t nowUtcSec,
                                  std::string const& band, std::string const& mode);

  static std::string upperTrim (std::string const& s);
  static std::string stripBrackets (std::string const& s);
  void placeManual (QsoSlot& slot, NextPick const& p, int64_t nowUtcSec);
  void promoteNext (int64_t nowUtcSec, PeriodResult* result);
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
  int findUnansweredBumpableSlot () const;
};

} // namespace omnijt

#endif // OMNIJT_MULTI_QSO_SEQUENCER_HPP_
