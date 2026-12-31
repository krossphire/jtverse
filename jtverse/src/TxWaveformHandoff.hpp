// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// alpha11: waterfall TX marker planning and thread-safe mid-TX waveform handoff.
#ifndef OMNIJT_ALPHA11_TX_HPP_
#define OMNIJT_ALPHA11_TX_HPP_

#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "jtverse/src/MultiStreamTx.hpp"
#include "jtverse/src/MultiQsoSequencer.hpp"

namespace omnijt
{
  struct TxMarker
  {
    TxMarker () = default;
    TxMarker (int s, double f) : slotNo (s), freqHz (f) {}
    int slotNo {1};          // 1-based slot number, as shown on the slot cards
    double freqHz {0.0};   // relative to nominal dial, same as the yellow Tx lines
    bool operator== (TxMarker const& o) const { return slotNo == o.slotNo && freqHz == o.freqHz; }
  };

  // One-based slot for each message, mirroring the order in which the
  // sequencer messages are collected. CQ or unowned messages fall back to order.
  inline std::vector<int> markerSlotsFor (std::vector<std::string> const& msgs,
                                          std::vector<QsoSlot> const& qsoSlotData)
  {
    std::vector<int> out;
    std::vector<bool> used (qsoSlotData.size (), false);
    for (std::size_t i = 0; i < msgs.size (); ++i)
      {
        int found = 0;
        for (std::size_t j = 0; j < qsoSlotData.size (); ++j)
          {
            if (!used[j] && !qsoSlotData[j].isEmpty () && qsoSlotData[j].nextTxMessage == msgs[i]
                && !msgs[i].empty ())
              {
                used[j] = true;
                found = static_cast<int> (j) + 1;
                break;
              }
          }
        out.push_back (found);
      }
    for (std::size_t i = 0; i < out.size (); ++i)
      {
        if (out[i] != 0) continue;
        int candidate = static_cast<int> (i) + 1;
        auto taken = [&out] (int c) {
          for (int v : out) if (v == c) return true;
          return false;
        };
        if (taken (candidate))
          {
            candidate = 1;
            while (taken (candidate)) ++candidate;
          }
        out[i] = candidate;
      }
    return out;
  }

  // Logical (nominal-dial) frequencies of the cluster for a given Tx Freq.
  inline std::vector<StreamSpec> clusterForTxFreq (std::vector<std::string> const& msgs,
                                                   int txFreq, int xit, TxMode mode)
  {
    std::vector<StreamSpec> out;
    if (msgs.empty ()) return out;
    auto const offsets = MultiStreamTx::defaultClusterOffsets (
      static_cast<double> (txFreq - xit), static_cast<int> (msgs.size ()), mode);
    for (std::size_t i = 0; i < msgs.size () && i < offsets.size (); ++i)
      out.push_back (StreamSpec (msgs[i], offsets[i]));
    return out;
  }

  inline std::vector<TxMarker> makeTxMarkers (int maxQsos, std::vector<StreamSpec> const& logical,
                                              std::vector<int> const& qsoSlotData)
  {
    std::vector<TxMarker> out;
    // Empty means: draw the stock single bracket, unchanged.
    if (maxQsos <= 1 || logical.size () < 2 || logical.size () > static_cast<std::size_t> (MultiStreamTx::kMaxStreams))
      return out;
    for (std::size_t i = 0; i < logical.size (); ++i)
      {
        int const slotNo = i < qsoSlotData.size () && qsoSlotData[i] >= 1 && qsoSlotData[i] <= 3
          ? qsoSlotData[i] : static_cast<int> (i) + 1;
        out.push_back (TxMarker (slotNo, logical[i].freqHz));
      }
    return out;
  }

  // alpha14 item 5: allow rebuilding/swapping an active multi-stream TX waveform
  // when a late decode pass arrives before audio starts or within stock late-start
  // tolerance (2.5 s for FT8, 1.0 s for FT4, or within 1.5 s before period start).
  inline bool canSwapLateMultiTx (bool audioStarted, double secInPeriod, double periodSec, bool isFt4)
  {
    if (!audioStarted) return true;
    double const maxLate = isFt4 ? 1.0 : 2.5;
    if (secInPeriod < 0.0 || periodSec <= 0.0) return false;
    return secInPeriod <= maxLate || secInPeriod >= (periodSec - 1.5);
  }

  struct ReplacementWave
  {
    std::vector<float> samples;
    std::uint64_t id {0};
  };

  // GUI thread publishes immutable buffers; the audio thread only reads them.
  // foxcom_.wave is never written through this handoff.
  class MultiTxHandoff
  {
  public:
    using Wave = std::shared_ptr<ReplacementWave const>;

    // GUI: a new transmission cycle starts.
    void beginPeriod ()
    {
      Wave old;
      std::vector<Wave> oldKeep;
      {
        std::lock_guard<std::mutex> l (mu_);
        old.swap (published_);
        // M2: keep any buffer the audio thread may still hold (use_count > 1),
        // so cur_.reset() on the audio thread never frees it there.
        std::vector<Wave> stillShared;
        for (auto& w : keep_)
          {
            if (w && w.use_count () > 1) stillShared.push_back (w);
          }
        oldKeep.swap (keep_);
        keep_.swap (stillShared);
        started_ = false;
        ended_ = false;
        hold_ = false;
        silent_ = false;
        session_ = ++sessionCounter_;
        dirty_.store (true);
      }
    }

    // GUI: transmission ended. Drop any pending hold.
    void endPeriod ()
    {
      std::lock_guard<std::mutex> l (mu_);
      ended_ = true;
      hold_ = false;
      dirty_.store (true);
    }

    // GUI. Returns true if the rig change must wait until the audio is silent.
    bool publish (std::vector<float>&& samples, bool rigChanges)
    {
      auto w = std::make_shared<ReplacementWave> ();
      w->samples = std::move (samples);
      std::lock_guard<std::mutex> l (mu_);
      w->id = ++idCounter_;
      published_ = w;
      for (std::size_t i = 0; i < keep_.size ();)
        {
          if (keep_[i].use_count () == 1) keep_.erase (keep_.begin () + static_cast<std::ptrdiff_t> (i));
          else ++i;
        }
      keep_.push_back (w);
      if (rigChanges && !ended_)
        {
          hold_ = true;
        }
      dirty_.store (true);
      // If audio hasn't started, the GUI applies the rig immediately.
      return hold_ && started_;
    }

    bool isSilentForRig () const
    {
      std::lock_guard<std::mutex> l (mu_);
      return silent_ || !started_ || ended_;
    }

    // GUI: the rig now has the new offset; allow the new audio to fade in.
    void releaseRigHold ()
    {
      std::lock_guard<std::mutex> l (mu_);
      hold_ = false;
      dirty_.store (true);
    }

    friend class MultiTxPlayer;

  private:
    mutable std::mutex mu_;
    Wave published_;
    std::vector<Wave> keep_;   // keeps deallocation on the GUI thread
    std::uint64_t idCounter_ {0};
    std::uint64_t session_ {0};
    std::uint64_t sessionCounter_ {0};
    bool started_ {false};
    bool ended_ {false};
    bool hold_ {false};
    bool silent_ {false};
    std::atomic<bool> dirty_ {false};
  };

  inline MultiTxHandoff& multiTxHandoff ()
  {
    static MultiTxHandoff h;
    return h;
  }

  // Audio-thread playback state.
  class MultiTxPlayer
  {
  public:
    explicit MultiTxPlayer (MultiTxHandoff& h = multiTxHandoff ()) : h_ (h) {}

    void start (unsigned frameRate, bool multi)
    {
      std::lock_guard<std::mutex> l (h_.mu_);
      cur_.reset ();
      phase_ = Steady;
      pos_ = 0;
      len_ = frameRate >= 100 ? frameRate / 100 : 1;   // 10 ms out + 10 ms in
      enabled_ = multi;
      seen_ = 0;
      if (multi && !h_.ended_)
        {
          h_.started_ = true;
          h_.silent_ = false;
          cur_ = h_.published_;
          seen_ = cur_ ? cur_->id : 0;
          if (h_.hold_)
            {
              // Rig offset is being applied right now; start silent until it is done.
              phase_ = Wait;
              h_.silent_ = true;
            }
        }
      session_ = h_.session_;
      h_.dirty_.store (false);
    }

    void stop ()
    {
      std::lock_guard<std::mutex> l (h_.mu_);
      cur_.reset ();
      phase_ = Steady;
      enabled_ = false;
      if (h_.session_ == session_)
        {
          h_.started_ = false;
          h_.silent_ = false;
        }
    }

    // original: sample from foxcom_.wave (or 0 when out of range).
    float sample (unsigned index, float original)
    {
      if (!enabled_) return original;
      if (phase_ == Steady && h_.dirty_.load (std::memory_order_acquire))
        {
          std::unique_lock<std::mutex> l (h_.mu_, std::try_to_lock);
          if (l.owns_lock ())
            {
              h_.dirty_.store (false);
              if (h_.session_ == session_ && h_.published_ && h_.published_->id != seen_)
                {
                  phase_ = Out;
                  pos_ = 0;
                }
            }
        }

      if (phase_ == Steady) return cur_ ? at (cur_, index) : original;

      if (phase_ == Out)
        {
          ++pos_;
          float const v = cur_ ? at (cur_, index) : original;
          double const g = 0.5 * (1.0 + std::cos (kPi * static_cast<double> (pos_) / len_));
          if (pos_ >= len_)
            {
              phase_ = Wait;
              pos_ = 0;
              std::unique_lock<std::mutex> l (h_.mu_, std::try_to_lock);
              if (l.owns_lock () && h_.session_ == session_) h_.silent_ = true;
              return 0.0f;
            }
          return static_cast<float> (v * g);
        }

      if (phase_ == Wait)
        {
          std::unique_lock<std::mutex> l (h_.mu_, std::try_to_lock);
          if (l.owns_lock ())
            {
              if (h_.session_ != session_)
                {
                  // A new transmission is being prepared; this one is ending.
                  return 0.0f;
                }
              h_.silent_ = true;
              if (!h_.hold_)
                {
                  if (h_.published_)
                    {
                      cur_ = h_.published_;
                      seen_ = cur_->id;
                    }
                  h_.silent_ = false;
                  h_.dirty_.store (false);
                  phase_ = In;
                  pos_ = 0;
                  return 0.0f;   // first fade-in sample is zero
                }
            }
          return 0.0f;
        }

      // In
      ++pos_;
      double const g = 0.5 * (1.0 - std::cos (kPi * static_cast<double> (pos_) / len_));
      float const v = cur_ ? at (cur_, index) : original;
      if (pos_ >= len_)
        {
          phase_ = Steady;
          pos_ = 0;
        }
      return static_cast<float> (v * g);
    }

  private:
    static constexpr double kPi = 3.141592653589793238462;
    static float at (MultiTxHandoff::Wave const& w, unsigned index)
    {
      return index < w->samples.size () ? w->samples[index] : 0.0f;
    }

    enum Phase { Steady, Out, Wait, In };
    MultiTxHandoff& h_;
    MultiTxHandoff::Wave cur_;
    Phase phase_ {Steady};
    unsigned pos_ {0};
    unsigned len_ {480};
    bool enabled_ {false};
    std::uint64_t seen_ {0};
    std::uint64_t session_ {0};
  };
}
#endif
