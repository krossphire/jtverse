// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Audio-thread helper for Modulator: two-tone bench signal and multi-stream playback.
// Zero locks, zero heap allocations on the audio thread.

#ifndef OMNIJT_MODULATOR_HOOK_HPP
#define OMNIJT_MODULATOR_HOOK_HPP

#include "jtverse/src/TxWaveformHandoff.hpp"
#include "jtverse/src/DummyLoadBench.hpp"
#include "jtverse/src/MultiStreamTx.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace omnijt {

class ModulatorHook
{
public:
  static constexpr double kTwoPi = 2.0 * 3.141592653589793238462;

  void onStart (bool tuning, double toneSpacing, unsigned frameRate, unsigned ic)
  {
    // M1/M4: latch two-tone state on the audio thread so GUI flag clears cannot
    // switch an active modulator back to a 0 dBFS single tone.
    if (tuning)
      {
        int const loopLen = omnijt::twoToneLoopSamples ();
        twoToneLatched_ = (loopLen > 0);
        twoToneLoopLen_ = twoToneLatched_ ? loopLen : 0;
      }
    else
      {
        twoToneLatched_ = false;
        twoToneLoopLen_ = 0;
      }
    twoToneFadingOut_ = false;
    twoToneFadeOutPos_ = 0;
    twoToneFadeOutLen_ = 0;
    twoToneFadeDone_ = false;

    // M3: on the multi-stream sentinel path (-4), apply a 10 ms raised-cosine
    // fade-in when playback starts mid-waveform (ic > 0).
    bool const isMultiSentinel = !tuning
      && toneSpacing <= omnijt::MultiStreamTx::kModulatorToneSpacingSentinel + 0.5;
    lateStartFadeLen_ = (isMultiSentinel && ic > 0) ? std::max (1u, frameRate / 100u) : 0u;
    lateStartFadePos_ = 0;
    multiTxPlayer_.start (frameRate, isMultiSentinel);
  }

  // Returns true if two-tone fade-out absorbed tune(false) and caller should return.
  bool onTune (bool newState, bool active, unsigned frameRate)
  {
    if (newState)
      {
        int const loopLen = omnijt::twoToneLoopSamples ();
        twoToneLatched_ = (loopLen > 0);
        twoToneLoopLen_ = twoToneLatched_ ? loopLen : 0;
        twoToneFadingOut_ = false;
        twoToneFadeOutPos_ = 0;
        twoToneFadeOutLen_ = 0;
        twoToneFadeDone_ = false;
        return false;
      }
    if (twoToneLatched_ && active)
      {
        // M3: fade out two-tone over ~10 ms before going idle instead of an abrupt cut.
        twoToneFadingOut_ = true;
        twoToneFadeOutPos_ = 0;
        twoToneFadeOutLen_ = std::max (1u, frameRate / 100u);
        return true;
      }
    return false;
  }

  void onClose ()
  {
    twoToneLatched_ = false;
    twoToneLoopLen_ = 0;
    twoToneFadingOut_ = false;
    twoToneFadeOutPos_ = 0;
    twoToneFadeOutLen_ = 0;
    twoToneFadeDone_ = false;
    lateStartFadeLen_ = 0;
    lateStartFadePos_ = 0;
    multiTxPlayer_.stop ();
  }

  bool twoToneActive () const { return twoToneLatched_; }
  // H1: true once the two-tone fade-out has reached silence.
  bool twoToneFadeFinished () const { return twoToneFadeDone_; }

  bool isMultiStreamSentinel (double toneSpacing) const
  {
    return toneSpacing <= omnijt::MultiStreamTx::kModulatorToneSpacingSentinel + 0.5;
  }

  int16_t nextTwoToneSample (unsigned ic, float const * foxWave, int64_t foxWaveLen,
                             double & amp, bool & tuning)
  {
    int64_t const idx = (twoToneLoopLen_ > 0) ? (static_cast<int64_t> (ic) % twoToneLoopLen_) : -1;
    float wf = (idx >= 0 && idx < foxWaveLen) ? foxWave[idx] : 0.0f;
    if (twoToneFadingOut_)
      {
        if (twoToneFadeOutPos_ < twoToneFadeOutLen_)
          {
            double const phase = 0.5 * kTwoPi * static_cast<double> (twoToneFadeOutPos_)
              / static_cast<double> (twoToneFadeOutLen_);
            double const gain = 0.5 * (1.0 + std::cos (phase));
            wf = static_cast<float> (static_cast<double> (wf) * gain);
            ++twoToneFadeOutPos_;
          }
        else
          {
            wf = 0.0f;
            amp = 0.0;
            // H1: keep m_tuning set. Clearing it here let the very next sample
            // fall into the stock precomputed-wave branch (FT8/FT4 Tune uses
            // toneSpacing -3/-2), which plays foxcom_.wave at full scale and,
            // after long Tune runs, indexes itone[] past its end. The caller
            // checks twoToneFadeFinished() and goes idle instead.
            (void) tuning;
            twoToneFadeDone_ = true;
          }
      }
    return omnijt::MultiStreamTx::quantizeSampleTpdf (wf, ditherState_);
  }

  int16_t nextMultiStreamSample (unsigned ic, float const * foxWave, int64_t foxWaveLen)
  {
    int64_t const idx = static_cast<int64_t> (ic);
    float wf = (idx >= 0 && idx < foxWaveLen) ? foxWave[idx] : 0.0f;
    wf = multiTxPlayer_.sample (ic, wf);
    if (lateStartFadePos_ < lateStartFadeLen_)
      {
        double const phase = 0.5 * kTwoPi * static_cast<double> (lateStartFadePos_)
          / static_cast<double> (lateStartFadeLen_);
        double const gain = 0.5 * (1.0 - std::cos (phase));
        wf = static_cast<float> (static_cast<double> (wf) * gain);
        ++lateStartFadePos_;
      }
    return omnijt::MultiStreamTx::quantizeSampleTpdf (wf, ditherState_);
  }

private:
  uint64_t ditherState_ {0x5A17C0FFEE1234ULL};
  bool twoToneLatched_ {false};
  int twoToneLoopLen_ {0};
  unsigned lateStartFadeLen_ {0};
  unsigned lateStartFadePos_ {0};
  bool twoToneFadingOut_ {false};
  unsigned twoToneFadeOutPos_ {0};
  unsigned twoToneFadeOutLen_ {0};
  bool twoToneFadeDone_ {false};
  omnijt::MultiTxPlayer multiTxPlayer_;
};

} // namespace omnijt

#endif // OMNIJT_MODULATOR_HOOK_HPP
