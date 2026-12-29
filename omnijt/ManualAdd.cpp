// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// alpha4: manual click-to-add from the decode list (Max QSOs > 1), the single
// Next spot, cycle waiting, and per-slot drop/pause. Qt-free.

#include "MultiQsoSequencer.hpp"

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
  fillSlot (slot, p.input, p.txParity, nowUtcSec);
  slot.index = idx;
  slot.pinned = true;
  slot.manualDupe = p.dupeConfirmed;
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

void MultiQsoSequencer::promoteNext (int64_t nowUtcSec, PeriodResult* result)
{
  (void) result;
  if (!hasNext_) return;
  int const locked = lockedTxParity ();
  if (locked >= 0 && locked != nextStorage_.txParity) { nextStorage_.cycleWait = true; return; }
  int target = -1;
  for (int i = 0; i < maxQsos_; ++i)
    {
      if (slots_[static_cast<size_t> (i)].isEmpty ()) { target = i; break; }
    }
  if (target < 0) { nextStorage_.cycleWait = false; return; }
  NextPick p = nextStorage_;
  hasNext_ = false;
  placeManual (slots_[static_cast<size_t> (target)], p, nowUtcSec);
  emitManual (eventCb_, "promoted", target, p.call, "moved from Next into a free slot", "", p.txParity);
}

ManualAddResult MultiQsoSequencer::manualAdd (DecodedInput const& d, int rxPeriodParity, int64_t nowUtcSec,
                                             std::string const& band, std::string const& mode,
                                             int preferredSlot, bool dupeConfirmed)
{
  ManualAddResult res;
  std::string const call = normalizeCall (d.fromCall);
  if (call.empty () || call == normalizeCall (myCall_)) return res;
  if (maxQsos_ <= 1) return res;

  if (hasNext_ && nextStorage_.call == call) { res.status = ManualAddStatus::AlreadyActive; return res; }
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
    nextStorage_ = p; hasNext_ = true;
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
      if (s.step != QsoStep::Grid && s.step != QsoStep::Report) continue;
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
  if (index < 0 || index >= maxQsos_) return false;
  auto& s = slots_[static_cast<size_t> (index)];
  if (s.isEmpty ()) return false;
  std::string const call = s.call;
  int const parity = s.txParity;
  s = QsoSlot {};
  s.index = index;
  emitManual (eventCb_, "drop", index, call, "dropped by operator", "", parity);
  return true;
}

bool MultiQsoSequencer::togglePauseSlot (int index)
{
  if (index < 0 || index >= maxQsos_) return false;
  auto& s = slots_[static_cast<size_t> (index)];
  if (s.isEmpty () || s.step == QsoStep::Logged) return false;
  s.paused = !s.paused;
  emitManual (eventCb_, s.paused ? "pause" : "resume", index, s.call,
              s.paused ? "paused by operator" : "resumed by operator", "", s.txParity);
  return true;
}

} // namespace omnijt
