// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// alpha11: clear-spot TX placement (Qt-free scoring).

#ifndef OMNIJT_CLEAR_SPOT_HPP_
#define OMNIJT_CLEAR_SPOT_HPP_

#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdint>
#include <string>

namespace omnijt {

struct SpotDecode {
  double freqHz = 0.0;
  int snr = -10;
};

struct ClearSpotInput {
  // Spectrum in dB, bin i centered at i * binHz. Average of the last ~2 RX periods.
  std::vector<float> spectrumDb;
  double binHz = 1500.0 / 2048.0;
  std::vector<SpotDecode> decodes;   // decodes from the last ~2 RX periods
  double currentHz = 1500.0;         // current TX base (lowest stream), audio Hz
  int streams = 1;                  // 1..3
  double spacingHz = 60.0;          // FT8 60, FT4 100
  double rxHz = 1500.0;
  bool fakeIt = false;              // split Fake It: audio must stay in one XIT window
  double fakeItAudioHz = 1500.0;    // audio of currentHz under Fake It (1500..2000)
  double hysteresisDb = 1.5;        // stay put if current is within this of the best
};

struct ClearSpotResult {
  bool valid = false;
  double chosenHz = 1500.0;   // audio Hz of the lowest stream
  bool moved = false;
  double currentScoreDb = 0.0;
  double chosenScoreDb = 0.0;
  std::string reason;
  int candidates = 0;
};

inline double clearSpotSignalWidth (double spacingHz) { return std::max (50.0, spacingHz - 10.0); }

// Width of the patch needed: ~50 Hz for 1, ~120 Hz for 2, ~180 Hz for 3 (FT8).
inline double clearSpotClusterWidth (int streams, double spacingHz)
{
  int const n = std::max (1, std::min (3, streams));
  return clearSpotSignalWidth (spacingHz) + spacingHz * (n - 1);
}

// Score of placing the lowest stream at audio frequency f: the loudest point
// inside the cluster patch (plus a small margin), relative to the band floor.
// Higher means busier. Returns a large value if the patch is out of bounds.
inline double clearSpotScore (ClearSpotInput const& in, double f)
{
  double const width = clearSpotClusterWidth (in.streams, in.spacingHz);
  double const margin = 25.0;
  double lo = f - margin;
  double hi = f + width + margin;
  double const lowBound = in.fakeIt ? 1500.0 : 250.0;
  double const highBound = in.fakeIt ? 2000.0 : 2750.0;
  if (f < lowBound || f + width > highBound) return 1e6;
  // Avoid our own RX frequency (with 25 Hz guard on each side of RX passband).
  double const sigW = clearSpotSignalWidth (in.spacingHz);
  if (in.rxHz + sigW + margin > f && in.rxHz - margin < f + width) return 1e5;

  if (in.spectrumDb.empty ()) return 1e6;
  std::vector<float> sorted = in.spectrumDb;
  std::nth_element (sorted.begin (), sorted.begin () + sorted.size () / 4, sorted.end ());
  double const floorDb = sorted[sorted.size () / 4];

  double worst = -1e9;
  int i0 = std::max (0, static_cast<int> (std::floor (lo / in.binHz)));
  int i1 = std::min (static_cast<int> (in.spectrumDb.size ()) - 1, static_cast<int> (std::ceil (hi / in.binHz)));
  for (int i = i0; i <= i1; ++i) worst = std::max (worst, static_cast<double> (in.spectrumDb[static_cast<size_t> (i)]));
  if (worst < -1e8) return 1e6;
  double score = worst - floorDb;

  // Decodes: strong signals add occupancy across their own ~signal width.
  for (auto const& d : in.decodes)
    {
      double const dLo = d.freqHz - 10.0;
      double const dHi = d.freqHz + sigW + 10.0;
      if (dHi > lo && dLo < hi)
        {
          double const strength = std::max (0.0, static_cast<double> (d.snr) + 24.0) * 0.25;
          score += 2.0 + strength;
        }
    }
  return score;
}

// One RX period of observations.
struct SpotPeriod {
  std::vector<float> spectrumDb;
  std::vector<SpotDecode> decodes;
};

// Energy of the cluster patch above the band floor (dB), using the loudest bin.
inline double clearSpotEnergyDb (ClearSpotInput const& in, std::vector<float> const& spectrum, double fAudio)
{
  if (spectrum.empty ()) return 0.0;
  std::vector<float> sorted = spectrum;
  std::nth_element (sorted.begin (), sorted.begin () + sorted.size () / 4, sorted.end ());
  double const floorDb = sorted[sorted.size () / 4];
  double const width = clearSpotClusterWidth (in.streams, in.spacingHz);
  double worst = -1e9;
  int i0 = std::max (0, static_cast<int> (std::floor (fAudio / in.binHz)));
  int i1 = std::min (static_cast<int> (spectrum.size ()) - 1, static_cast<int> (std::ceil ((fAudio + width) / in.binHz)));
  for (int i = i0; i <= i1; ++i) worst = std::max (worst, static_cast<double> (spectrum[static_cast<size_t> (i)]));
  return worst < -1e8 ? 0.0 : worst - floorDb;
}

// Is a decoded signal within ~25 Hz of any of our streams?
inline bool clearSpotDecodeOverlap (ClearSpotInput const& in, std::vector<SpotDecode> const& decodes, double fAudio)
{
  int const n = std::max (1, std::min (3, in.streams));
  double const sigW = clearSpotSignalWidth (in.spacingHz);
  constexpr double kGuardHz = 25.0;
  for (int k = 0; k < n; ++k)
    {
      double const sLo = fAudio + k * in.spacingHz;
      double const sHi = sLo + sigW;
      for (auto const& d : decodes)
        {
          double const dLo = d.freqHz;
          double const dHi = d.freqHz + sigW;
          if (sHi + kGuardHz >= dLo && sLo - kGuardHz <= dHi) return true;
        }
    }
  return false;
}

// Strong hysteresis: the current spot is OK (stay) unless it is actually bad:
//  - a decoded signal within ~25 Hz of any of our streams in the latest period, or
//  - energy above the busy threshold in at least 2 of the last 3 periods.
// history: oldest first, latest last (up to 3 periods).
inline bool clearSpotCurrentIsBad (ClearSpotInput const& in, std::vector<SpotPeriod> const& history, double busyDb = 12.0)
{
  if (history.empty ()) return false;
  double const audio = in.fakeIt ? in.fakeItAudioHz : in.currentHz;
  if (clearSpotDecodeOverlap (in, history.back ().decodes, audio)) return true;
  int busy = 0;
  size_t const start = history.size () > 3 ? history.size () - 3 : 0;
  for (size_t i = start; i < history.size (); ++i)
    if (clearSpotEnergyDb (in, history[i].spectrumDb, audio) >= busyDb) ++busy;
  return busy >= 2;
}

// Herd-behavior guards and move bookkeeping.
struct ClearSpotLimits {
  int64_t dwellSec = 300;        // stay at least 5 minutes once placed unless truly bad
  int maxMovesPer10Min = 3;      // a few moves per 10 minutes
  double busyDb = 12.0;          // energy above floor counted as busy
  double acceptWithinDb = 6.0;   // acceptable spots: within this of the best candidate
};

struct ClearSpotState {
  int64_t placedUtc = 0;             // when we last placed (0 = never placed)
  bool movedSinceQsoEnd = false;     // one move per QSO end
  std::vector<int64_t> moveTimes;    // recent move times
  bool placedByUs = false;
};

// Candidate spot was decoded or seen (busy energy) in any of the last 4 periods.
inline bool clearSpotSeenRecently (ClearSpotInput const& in, std::vector<SpotPeriod> const& history,
                                   double fAudio, double busyDb)
{
  size_t const start = history.size () > 4 ? history.size () - 4 : 0;
  for (size_t i = start; i < history.size (); ++i)
    {
      if (clearSpotDecodeOverlap (in, history[i].decodes, fAudio)) return true;
      if (clearSpotEnergyDb (in, history[i].spectrumDb, fAudio) >= busyDb) return true;
    }
  return false;
}

// random01: returns a uniform value in [0, 1).
// qsoEnded: a QSO ended since the previous assessment (opens one move opportunity).
template <typename Rng>
inline ClearSpotResult chooseClearSpot (ClearSpotInput const& in, std::vector<SpotPeriod> const& history,
                                       ClearSpotState& st, int64_t nowUtc, bool qsoEnded,
                                       Rng random01, ClearSpotLimits const& lim = ClearSpotLimits {})
{
  ClearSpotResult r;
  if (in.spectrumDb.empty ()) return r;
  r.valid = true;
  r.chosenHz = in.currentHz;
  if (qsoEnded) st.movedSinceQsoEnd = false;

  if (!clearSpotCurrentIsBad (in, history, lim.busyDb)) { r.reason = "current spot OK"; return r; }
  double const audio = in.fakeIt ? in.fakeItAudioHz : in.currentHz;
  bool const trulyBad = !history.empty () && clearSpotDecodeOverlap (in, history.back ().decodes, audio);

  if (st.movedSinceQsoEnd) { r.reason = "already moved since the last QSO ended"; return r; }
  if (st.placedByUs && !trulyBad && nowUtc - st.placedUtc < lim.dwellSec)
    { r.reason = "minimum dwell (5 min)"; return r; }
  int recent = 0;
  for (auto t : st.moveTimes) if (nowUtc - t < 600) ++recent;
  if (recent >= lim.maxMovesPer10Min) { r.reason = "move limit per 10 minutes reached"; return r; }

  double const step = 10.0;
  double const width = clearSpotClusterWidth (in.streams, in.spacingHz);
  double const lowBound = in.fakeIt ? 1500.0 : 250.0;
  double const highBound = in.fakeIt ? 2000.0 : 2750.0;
  double const logicalOffset = in.fakeIt ? in.currentHz - in.fakeItAudioHz : 0.0;
  double const currentAudio = audio;
  double const cur = clearSpotScore (in, currentAudio);

  struct Cand { double f; double s; };
  std::vector<Cand> cands;
  double best = 1e9;
  for (double f = lowBound; f + width <= highBound + 1e-6; f += step)
    {
      if (std::fabs (f - currentAudio) < 1.0) continue;
      double const s = clearSpotScore (in, f);
      if (s >= 1e5) continue;
      if (clearSpotSeenRecently (in, history, f, lim.busyDb)) continue;
      // Spectrum-only comparison; a decode overlap already marked the current spot bad.
      if (!trulyBad && s + 3.0 > cur && cur < 1e5) continue;   // must be clearly better
      cands.push_back ({f, s});
      best = std::min (best, s);
    }
  if (cands.empty ()) { r.reason = "no clear spot available"; return r; }

  // Weighted random among acceptable spots, favouring better ones.
  std::vector<Cand> ok;
  double total = 0.0;
  for (auto const& c : cands)
    if (c.s <= best + lim.acceptWithinDb) { ok.push_back (c); total += std::exp (-(c.s - best) / 2.0); }
  double pick = random01 () * total;
  Cand chosen = ok.back ();
  for (auto const& c : ok)
    {
      pick -= std::exp (-(c.s - best) / 2.0);
      if (pick <= 0.0) { chosen = c; break; }
    }
  r.chosenHz = chosen.f + logicalOffset;
  r.moved = std::fabs (r.chosenHz - in.currentHz) >= 1.0;
  r.candidates = static_cast<int> (ok.size ());
  r.reason = trulyBad ? "decoded signal within 25 Hz of our stream" : "spot busy in at least 2 of the last 3 periods";
  if (r.moved)
    {
      st.placedUtc = nowUtc;
      st.placedByUs = true;
      st.movedSinceQsoEnd = true;
      st.moveTimes.push_back (nowUtc);
      while (!st.moveTimes.empty () && nowUtc - st.moveTimes.front () >= 600) st.moveTimes.erase (st.moveTimes.begin ());
    }
  return r;
}

// Guard: may the TX frequency be moved automatically now?
struct ClearSpotGuard {
  bool enabled = true;        // JTverse setting
  bool holdTxFreq = false;    // Hold Tx Freq checked
  bool manualOverride = false;// user moved Tx Freq during this QSO
  bool qsoInProgress = false; // any affected stream is mid-QSO
  bool transmitting = false;
  bool ft8orFt4 = true;
};

inline bool clearSpotAllowed (ClearSpotGuard const& g)
{
  return g.enabled && !g.holdTxFreq && !g.manualOverride && !g.qsoInProgress && !g.transmitting && g.ft8orFt4;
}

} // namespace omnijt

#endif
