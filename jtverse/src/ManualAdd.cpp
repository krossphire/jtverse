// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// alpha4: manual click-to-add from the decode list (Max QSOs > 1), the single
// Next spot, cycle waiting, and per-slot drop/pause. Qt-free.

#include "jtverse/src/MultiQsoSequencer.hpp"

#include <algorithm>

namespace omnijt {

int MultiQsoSequencer::lockedTxParity () const
{
  for (auto const& s : slots_)
    {
      if (!s.isEmpty () && s.step != QsoStep::Logged) return s.txParity;
    }
  return -1;
}

void MultiQsoSequencer::placeManual (QsoSlot& slot, NextPick const& p, int64_t nowUtcSec)
{
  int const idx = slot.index;
  // The reply to a manual pick depends on the decoded message, not on which
  // automation button was last used.
  SequencerMode const saved = mode_;
  DecodedInput input = p.input;
  bool const toMe = normalizeCall (input.toCall) == normalizeCall (myCall_);
  mode_ = (toMe && (input.kind == MessageKind::Grid || input.kind == MessageKind::Report
                    || input.kind == MessageKind::RReport))
            ? SequencerMode::Run : SequencerMode::Hunt;
  fillSlot (slot, input, p.txParity, nowUtcSec);
  mode_ = saved;
  slot.index = idx;
  slot.pinned = true;
  slot.manualDupe = p.dupeConfirmed;
  waitingCallers_.erase (std::remove_if (waitingCallers_.begin (), waitingCallers_.end (),
    [&] (WaitingCaller const& w) { return normalizeCall (w.input.fromCall) == p.call; }),
    waitingCallers_.end ());
}

namespace {
void emitManual (SequencerEventCallback const& cb, char const * type, int slot,
                 std::string const& call, std::string const& reason, std::string const& other, int parity)
{
  if (!cb) return;
  SequencerEventInfo ev;
  ev.type = type;
  ev.slot = slot;
  ev.call = call;
  ev.reason = reason;
  ev.other = other;
  ev.txParity = parity;
  cb (ev);
}
} // namespace

void MultiQsoSequencer::popNext (int index)
{
  std::vector<NextPick> all;
  if (hasNext_) all.push_back (nextStorage_);
  all.insert (all.end (), moreNext_.begin (), moreNext_.end ());
  if (index >= 0 && index < static_cast<int> (all.size ())) all.erase (all.begin () + index);
  hasNext_ = !all.empty ();
  moreNext_.clear ();
  if (hasNext_)
    {
      nextStorage_ = all.front ();
      moreNext_.assign (all.begin () + 1, all.end ());
    }
}

void MultiQsoSequencer::clearNext ()
{
  hasNext_ = false;
  moreNext_.clear ();
  waitingCallers_.clear ();
}

void MultiQsoSequencer::promoteNext (int64_t nowUtcSec, PeriodResult* result)
{
  (void) result;
  if (hasNext_)
    {
      std::vector<NextPick> all;
      all.push_back (nextStorage_);
      all.insert (all.end (), moreNext_.begin (), moreNext_.end ());
      std::vector<NextPick> remaining;
      for (auto& n : all)
        {
          int const locked = lockedTxParity ();
          int target = -1;
          for (int i = 0; i < maxQsos_; ++i)
            if (slots_[static_cast<size_t> (i)].isEmpty ()) { target = i; break; }

          if (locked >= 0 && locked != n.txParity)
            {
              n.cycleWait = true;
              remaining.push_back (n);
            }
          else if (target < 0)
            {
              n.cycleWait = false;
              remaining.push_back (n);
            }
          else
            {
              placeManual (slots_[static_cast<size_t> (target)], n, nowUtcSec);
              emitManual (eventCb_, "promoted", target, n.call, "moved from Next into a free slot", "", n.txParity);
            }
        }
      hasNext_ = !remaining.empty ();
      moreNext_.clear ();
      if (hasNext_)
        {
          nextStorage_ = remaining.front ();
          moreNext_.assign (remaining.begin () + 1, remaining.end ());
        }
    }
}

void MultiQsoSequencer::setQueueContext (std::string const& band, std::string const& mode)
{
  std::string const b = upperTrim (band), m = upperTrim (mode);
  if ((!queueBand_.empty () && queueBand_ != b) || (!queueMode_.empty () && queueMode_ != m))
    {
      waitingCallers_.clear ();
      // Explicit manual picks from another band or mode must not be sent here.
      hasNext_ = false;
      moreNext_.clear ();
      lastCqPota_.clear ();
    }
  queueBand_ = b;
  queueMode_ = m;
}

void MultiQsoSequencer::pruneCallers (int64_t nowUtcSec)
{
  constexpr int64_t callerLifetimeSec = 180;
  waitingCallers_.erase (std::remove_if (waitingCallers_.begin (), waitingCallers_.end (),
    [&] (WaitingCaller const& w) {
      std::string const from = normalizeCall (w.input.fromCall);
      for (auto const& s : slots_)
        if (!s.isEmpty () && normalizeCall (s.call) == from) return true;
      if (priority_.blocklist.count (from) || priority_.blocklist.count (w.input.fromCall)) return true;
      if (nowUtcSec - w.lastHeard > callerLifetimeSec) return true;
      return isDupe (w.input, from, queueBand_, queueMode_, nowUtcSec);
    }), waitingCallers_.end ());
}

void MultiQsoSequencer::rememberCallers (std::vector<DecodedInput> const& decodes, int rxPeriodParity,
                                         int64_t nowUtcSec)
{
  for (auto const& d : decodes)
    {
      std::string const from = normalizeCall (d.fromCall);
      if (from.empty () || from == normalizeCall (myCall_) || normalizeCall (d.toCall) != normalizeCall (myCall_))
        continue;
      auto it = std::find_if (waitingCallers_.begin (), waitingCallers_.end (),
        [&] (WaitingCaller const& w) { return normalizeCall (w.input.fromCall) == from; });

      bool const terminal = d.kind == MessageKind::RR73 || d.kind == MessageKind::RRR
                            || d.kind == MessageKind::SeventyThree;
      bool const calling = d.kind == MessageKind::Grid || d.kind == MessageKind::Report
                           || d.kind == MessageKind::RReport;

      // Keep a manually queued caller's message current as well.
      auto updateManual = [&] (NextPick& n) {
        if (n.call != from || !calling) return;
        DecodedInput next = d;
        if (next.grid.empty ())
          {
            next.grid = n.input.grid;
            if (next.distanceKm <= 0.0) next.distanceKm = n.input.distanceKm;
          }
        n.input = next;
      };
      if (hasNext_) updateManual (nextStorage_);
      for (auto& n : moreNext_) updateManual (n);

      if (terminal)
        {
          if (it != waitingCallers_.end ()) waitingCallers_.erase (it);
          continue;
        }
      if (!calling) continue;
      bool activeSlot = false;
      for (auto const& s : slots_)
        if (!s.isEmpty () && normalizeCall (s.call) == from) activeSlot = true;
      if (activeSlot) continue;
      if (isDupe (d, from, queueBand_, queueMode_, nowUtcSec)) continue;
      if (priority_.blocklist.count (from)) continue;

      it = std::find_if (waitingCallers_.begin (), waitingCallers_.end (),
        [&] (WaitingCaller const& w) { return normalizeCall (w.input.fromCall) == from; });
      {
        // Per-decode parity is used only to distinguish mixed decode batches;
        // the period argument remains authoritative for callers of the core API.
        int const tx = rxPeriodParity == 0 ? 1 : 0;
        if (it != waitingCallers_.end ())
          {
            // G8: preserve previously learned grid and distance when a follow-up message has no grid.
            DecodedInput updated = d;
            if (updated.grid.empty ())
              {
                updated.grid = it->input.grid;
                if (updated.distanceKm <= 0.0) updated.distanceKm = it->input.distanceKm;
              }
            it->input = updated;
            it->lastHeard = nowUtcSec;
            it->txParity = tx;
          }
        else
          {
            WaitingCaller w;
            w.input = d;
            w.txParity = tx;
            w.lastHeard = nowUtcSec;
            waitingCallers_.push_back (w);
            emitManual (eventCb_, "queued", -1, from, "caller waiting for a free slot", "", tx);
          }
      }
    }
}

int MultiQsoSequencer::bestCaller (int64_t nowUtcSec) const
{
  int best = -1;
  int const locked = lockedTxParity ();
  std::vector<int64_t> bestKeys;
  for (size_t i = 0; i < waitingCallers_.size (); ++i)
    {
      auto const& w = waitingCallers_[i];
      if (locked >= 0 && w.txParity != locked) continue;
      if (isCoolingDown (w.input.fromCall, nowUtcSec)) continue;   // tweaks
      auto keys = rankKeys (w.input, i);
      if (best < 0 || keys > bestKeys)
        {
          best = static_cast<int> (i);
          bestKeys = std::move (keys);
        }
    }
  return best;
}

void MultiQsoSequencer::backfill (int64_t nowUtcSec, int preferredSlot)
{
  if (wrapUp_) return;
  promoteNext (nowUtcSec, nullptr);
  pruneCallers (nowUtcSec);
  for (int n = 0; n < maxQsos_; ++n)
    {
      int target = -1;
      if (preferredSlot >= 0 && preferredSlot < maxQsos_
          && slots_[static_cast<size_t> (preferredSlot)].isEmpty ()) target = preferredSlot;
      if (target < 0)
        for (int i = 0; i < maxQsos_; ++i)
          if (slots_[static_cast<size_t> (i)].isEmpty ()) { target = i; break; }
      if (target < 0) break;
      int const best = bestCaller (nowUtcSec);
      if (best < 0) break;
      WaitingCaller w = waitingCallers_[static_cast<size_t> (best)];
      waitingCallers_.erase (waitingCallers_.begin () + best);
      auto& slot = slots_[static_cast<size_t> (target)];
      SequencerMode const saved = mode_;
      mode_ = SequencerMode::Run;
      fillSlot (slot, w.input, w.txParity, nowUtcSec);
      mode_ = saved;
      slot.fresh = true;
      SequencerEventInfo ev;
      ev.type = "pick";
      ev.slot = target;
      ev.call = slot.call;
      ev.score = static_cast<double> (scoreCandidate (w.input));
      ev.reason = "waiting caller moved into a free slot";
      ev.message = slot.nextTxMessage;
      ev.retries = slot.tries;
      ev.txParity = slot.txParity;
      emitEvent (ev);
    }
}

std::vector<std::string> MultiQsoSequencer::waitingCalls () const
{
  std::vector<std::string> out;
  if (hasNext_) out.push_back (nextStorage_.call);
  for (auto const& n : moreNext_) out.push_back (n.call);
  std::vector<size_t> order;
  for (size_t i = 0; i < waitingCallers_.size (); ++i) order.push_back (i);
  std::stable_sort (order.begin (), order.end (), [&] (size_t a, size_t b) {
    int const locked = lockedTxParity ();
    bool const ca = locked < 0 || waitingCallers_[a].txParity == locked;
    bool const cb = locked < 0 || waitingCallers_[b].txParity == locked;
    if (ca != cb) return ca;
    return rankKeys (waitingCallers_[a].input, a) > rankKeys (waitingCallers_[b].input, b);
  });
  for (auto i : order) out.push_back (normalizeCall (waitingCallers_[i].input.fromCall));
  return out;
}

std::string MultiQsoSequencer::nextCall () const
{
  auto const calls = waitingCalls ();
  return calls.empty () ? std::string () : calls.front ();
}

bool MultiQsoSequencer::nextWaitingForCycle () const
{
  if (hasNext_) return nextStorage_.cycleWait;
  auto const calls = waitingCalls ();
  if (calls.empty ()) return false;
  int const locked = lockedTxParity ();
  return locked >= 0 && nextTxParity () != locked;
}

int MultiQsoSequencer::nextTxParity () const
{
  if (hasNext_) return nextStorage_.txParity;
  auto const calls = waitingCalls ();
  if (calls.empty ()) return 0;
  for (auto const& w : waitingCallers_)
    if (normalizeCall (w.input.fromCall) == calls.front ()) return w.txParity;
  return 0;
}

bool MultiQsoSequencer::hasMultiQsoWork () const
{
  if (hasNext_ || !moreNext_.empty ()) return true;
  for (auto const& s : slots_) if (!s.isEmpty ()) return true;
  return false;
}

ManualAddResult MultiQsoSequencer::manualAdd (DecodedInput const& d, int rxPeriodParity, int64_t nowUtcSec,
                                             std::string const& band, std::string const& mode,
                                             int preferredSlot, bool dupeConfirmed)
{
  ManualAddResult res;
  std::string const call = normalizeCall (d.fromCall);
  if (call.empty () || call == normalizeCall (myCall_)) return res;
  if (maxQsos_ <= 1) return res;
  clearCooldown (call);   // tweaks: a manual double-click ignores and clears the cool-down

  // G9: update band/mode context before checking Next so stale picks from another
  // band/mode are cleared first.
  if (maxQsos_ > 1) setQueueContext (band, mode);
  if (hasNext_ && nextStorage_.call == call) { res.status = ManualAddStatus::AlreadyActive; return res; }
  for (auto const& n : moreNext_)
    if (n.call == call) { res.status = ManualAddStatus::AlreadyActive; return res; }
  for (auto const& s : slots_)
    {
      if (!s.isEmpty () && normalizeCall (s.call) == call)
        {
          res.status = ManualAddStatus::AlreadyActive;
          res.slot = s.index;
          return res;
        }
    }

  NextPick p;
  p.input = d;
  p.call = call;
  p.txParity = (rxPeriodParity == 0) ? 1 : 0;
  p.dupeConfirmed = dupeConfirmed;
  p.band = band;
  p.mode = mode;

  auto queue = [&] (bool cycle) {
    p.cycleWait = cycle;
    waitingCallers_.erase (std::remove_if (waitingCallers_.begin (), waitingCallers_.end (),
      [&] (WaitingCaller const& w) { return normalizeCall (w.input.fromCall) == call; }),
      waitingCallers_.end ());
    if (!hasNext_) { nextStorage_ = p; hasNext_ = true; }
    else moreNext_.push_back (p);
    res.status = cycle ? ManualAddStatus::CycleWait : ManualAddStatus::QueuedNext;
    emitManual (eventCb_, cycle ? "cycle" : "next", -1, call,
                cycle ? "waiting in Next for its TX cycle" : "waiting in Next", "", p.txParity);
  };

  int const locked = lockedTxParity ();
  bool const otherCycle = (locked >= 0 && locked != p.txParity);

  // Drag onto a specific card.
  if (preferredSlot >= 0 && preferredSlot < maxQsos_)
    {
      auto& s = slots_[static_cast<size_t> (preferredSlot)];
      // If the target card holds the only active QSO, replacing it is allowed on either cycle.
      int lockedOthers = -1;
      for (auto const& o : slots_)
        {
          if (o.index == preferredSlot) continue;
          if (!o.isEmpty () && o.step != QsoStep::Logged) { lockedOthers = o.txParity; break; }
        }
      bool const otherCycleDrag = (lockedOthers >= 0 && lockedOthers != p.txParity);
      if (otherCycleDrag)
        {
          queue (true);
          return res;
        }
      if (s.isEmpty ())
        {
          placeManual (s, p, nowUtcSec);
          res.status = ManualAddStatus::Added;
        }
      else if (s.step != QsoStep::Logged)
        {
          res.replacedCall = s.call;
          placeManual (s, p, nowUtcSec);
          res.status = ManualAddStatus::Replaced;
        }
      else
        {
          queue (false);
          return res;
        }
      res.slot = preferredSlot;
      emitManual (eventCb_, "manual", preferredSlot, call,
                  res.replacedCall.empty () ? "added manually" : "added manually, replaced " + res.replacedCall,
                  res.replacedCall, p.txParity);
      return res;
    }

  if (otherCycle)
    {
      queue (true);
      return res;
    }

  for (int i = 0; i < maxQsos_; ++i)
    {
      auto& s = slots_[static_cast<size_t> (i)];
      if (s.isEmpty ())
        {
          placeManual (s, p, nowUtcSec);
          res.status = ManualAddStatus::Added;
          res.slot = i;
          emitManual (eventCb_, "manual", i, call, "added manually", "", p.txParity);
          return res;
        }
    }

  // All full: replace the least-advanced automatic, pre-report slot.
  int best = -1;
  int bestStep = 99;
  int mostTries = -1;
  for (int i = 0; i < maxQsos_; ++i)
    {
      auto const& s = slots_[static_cast<size_t> (i)];
      if (s.isEmpty () || s.pinned || s.paused) continue;
      // alpha11: a slot that has answered a caller with a report (Report) is a
      // started QSO and is kept through its tries; only pre-report Grid slots
      // (we called a CQing station, no report yet) may be replaced.
      if (s.step != QsoStep::Grid) continue;
      int const st = static_cast<int> (s.step);
      if (best < 0 || st < bestStep || (st == bestStep && s.tries > mostTries))
        {
          best = i;
          bestStep = st;
          mostTries = s.tries;
        }
    }
  if (best >= 0)
    {
      auto& s = slots_[static_cast<size_t> (best)];
      res.replacedCall = s.call;
      placeManual (s, p, nowUtcSec);
      res.status = ManualAddStatus::Replaced;
      res.slot = best;
      emitManual (eventCb_, "replace", best, call, "added manually, replaced " + res.replacedCall,
                  res.replacedCall, p.txParity);
      return res;
    }

  queue (false);
  return res;
}

bool MultiQsoSequencer::dropSlot (int index)
{
  if (index < 0 || index >= static_cast<int> (slots_.size ())) return false;
  auto& s = slots_[static_cast<size_t> (index)];
  if (s.isEmpty ()) return false;
  std::string const call = s.call;
  int const parity = s.txParity;
  s = QsoSlot {};
  s.index = index;
  emitManual (eventCb_, "drop", index, call, "dropped by operator", "", parity);
  return true;
}

bool MultiQsoSequencer::dropAndBackfill (int index, int64_t nowUtcSec, PeriodResult* released)
{
  if (index < 0 || index >= static_cast<int> (slots_.size ()) || slots_[static_cast<size_t> (index)].isEmpty ()) return false;
  auto const before = slots_[static_cast<size_t> (index)];
  if (!dropSlot (index)) return false;
  std::string const call = normalizeCall (before.call);
  waitingCallers_.erase (std::remove_if (waitingCallers_.begin (), waitingCallers_.end (),
    [&] (WaitingCaller const& w) { return normalizeCall (w.input.fromCall) == call; }),
    waitingCallers_.end ());
  if (before.logged || before.step == QsoStep::Logged)
    {
      for (auto it = heldLogged_.begin (); it != heldLogged_.end (); ++it)
        {
          if (normalizeCall (it->call) == call)
            {
              if (released) released->released.push_back (*it);
              heldLogged_.erase (it);
              break;
            }
        }
    }
  backfill (nowUtcSec, index);
  return true;
}

bool MultiQsoSequencer::noteExternalLog (std::string const& call, std::string const& band,
                                         std::string const& mode, int64_t nowUtcSec,
                                         PeriodResult* released)
{
  (void) released;
  sessionWorked_.note (call, band, mode, nowUtcSec);
  bool changed = false;
  for (auto& s : slots_)
    {
      if (s.isEmpty () || s.step == QsoStep::Logged || normalizeCall (s.call) != normalizeCall (call)) continue;
      bool const alreadyHeld = s.logged;
      // Preserve a final sign-off if the operator logged the contact before it was sent.
      if (s.step != QsoStep::RR73) s.nextTxMessage.clear ();
      s.step = QsoStep::Logged;
      s.logged = true;
      s.paused = false;
      s.timeOffUtcSec = nowUtcSec;
      if (!alreadyHeld)
        {
          CompletedQso q;
          q.call = s.call; q.grid = s.grid; q.country = s.country;
          q.rptSent = s.rptSent; q.rptRcvd = s.rptRcvd;
          q.band = band; q.mode = mode; q.distanceKm = s.distanceKm;
          q.freqHz = s.freqHz; q.txFreqHz = s.txFreqHz;
          q.timeOnUtcSec = s.timeOnUtcSec; q.timeOffUtcSec = nowUtcSec;
          q.newDxcc = s.neededDxcc; q.newBand = s.neededDxccOnBand; q.newCall = s.newCall;
          heldLogged_.push_back (q);
        }
      emitManual (eventCb_, "complete", s.index, s.call, "logged through the Log QSO path", "", s.txParity);
      changed = true;
      break;
    }
  pruneCallers (nowUtcSec);
  backfill (nowUtcSec);
  return changed;
}

bool MultiQsoSequencer::togglePauseSlot (int index)
{
  if (index < 0 || index >= static_cast<int> (slots_.size ())) return false;
  auto& s = slots_[static_cast<size_t> (index)];
  if (s.isEmpty () || s.step == QsoStep::Logged) return false;
  s.paused = !s.paused;
  emitManual (eventCb_, s.paused ? "pause" : "resume", index, s.call,
              s.paused ? "paused by operator" : "resumed by operator", "", s.txParity);
  return true;
}

bool MultiQsoSequencer::canLogAndMoveOn (QsoSlot const& s)
{
  if (s.isEmpty () || s.step == QsoStep::Logged || s.logged) return false;
  if (s.rptSent.empty () || s.rptRcvd.empty ()) return false;
  // Both reports are exchanged once we have received theirs and our report or
  // R+report has actually gone out on the air.
  if (s.step == QsoStep::RR73) return s.reportSent || s.rReportSent;
  return s.step == QsoStep::RReport && s.rReportSent;
}

bool MultiQsoSequencer::logAndMoveOn (int index, int64_t nowUtcSec,
                                      std::string const& band, std::string const& mode,
                                      CompletedQso * outQso, PeriodResult * released)
{
  if (index < 0 || index >= static_cast<int> (slots_.size ())) return false;
  auto& s = slots_[static_cast<size_t> (index)];
  if (!canLogAndMoveOn (s)) return false;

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

  sessionWorked_.note (s.call, band, mode, nowUtcSec);
  if (outQso) *outQso = q;
  if (released) released->released.push_back (q);

  SequencerEventInfo ev;
  ev.type = "complete";
  ev.slot = index;
  ev.call = s.call;
  ev.reason = "Log and Move On";
  ev.retries = s.tries;
  ev.txParity = s.txParity;
  emitEvent (ev);

  s = QsoSlot {};
  s.index = index;
  pruneExtraSlots ();
  int const pref = index < static_cast<int> (slots_.size ()) ? index : -1;
  backfill (nowUtcSec, pref);
  return true;
}

bool MultiQsoSequencer::activateWrapUp (bool singleMode)
{
  wrapUp_ = true;
  clearNext ();
  waitingCallers_.clear ();
  if (singleMode)
    {
      return false;
    }
  for (size_t i = 0; i < slots_.size (); ++i)
    {
      auto& s = slots_[i];
      if (!s.isEmpty () && s.step != QsoStep::Logged && !s.partnerReplied)
        {
          SequencerEventInfo ev;
          ev.type = "abandon";
          ev.slot = static_cast<int> (i);
          ev.call = s.call;
          ev.reason = "wrap-up: no reply yet";
          ev.retries = s.tries;
          ev.txParity = s.txParity;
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
      return true;
    }
  return false;
}

void MultiQsoSequencer::cancelWrapUp ()
{
  wrapUp_ = false;
}

std::vector<CompletedQso> MultiQsoSequencer::clearActiveForQsy (int64_t nowUtcSec,
                                                               std::string const& band,
                                                               std::string const& mode)
{
  wrapUp_ = false;
  drainCutoffGen_ = 0;
  auto completed = flushCompletedRr73Sent (nowUtcSec, band, mode);
  slots_.assign (static_cast<size_t> (maxQsos_), QsoSlot {});
  for (int i = 0; i < maxQsos_; ++i) slots_[static_cast<size_t> (i)].index = i;
  hasNext_ = false;
  moreNext_.clear ();
  waitingCallers_.clear ();
  heldLogged_.clear ();
  lastSnr_.clear ();
  // tweaks: cool-downs are cleared by syncCooldownContext when band or mode changes
  clearSingle ();
  return completed;
}

} // namespace omnijt
