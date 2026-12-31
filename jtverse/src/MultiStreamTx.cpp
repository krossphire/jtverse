// -*- Mode: C++ -*-
//
// JTverse — Multi-QSO fork of WSJT-Z (WSJT-X 3.0.0)
// Copyright (C) 2026 Andrew Holmes (K5PO) and contributors.
//
// This file is part of JTverse and is licensed under the GNU General Public
// License v3.0 or later (GPL-3.0-or-later). See COPYING for details.

#include "jtverse/src/MultiStreamTx.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <mutex>

#if defined(__has_include)
#  if __has_include("wsjtx_config.h")
#    include "wsjtx_config.h"
#  endif
#elif defined(OMNIJT_HAS_WSJTX_CONFIG)
#  include "wsjtx_config.h"
#endif

#ifndef OMNIJT_RX_ONLY
#define OMNIJT_RX_ONLY 1
#endif

namespace
{
  using fortran_charlen_t = std::size_t;

  extern "C" {
    void genft8_ (char* msg, int* i3, int* n3, char* msgsent, char ft8msgbits[],
                  int itone[], fortran_charlen_t, fortran_charlen_t);

    void genft4_ (char* msg, int* ichk, char* msgsent, char ft4msgbits[],
                  int itone[], fortran_charlen_t, fortran_charlen_t);

    void gen_ft8wave_ (int itone[], int* nsym, int* nsps, float* bt, float* fsample,
                       float* f0, float xjunk[], float wave[], int* icmplx, int* nwave);

    void gen_ft4wave_ (int itone[], int* nsym, int* nsps, float* fsample, float* f0,
                       float xjunk[], float wave[], int* icmplx, int* nwave);
  }

  inline int clampInt (int v, int lo, int hi)
  {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
  }

  std::mutex& fortranGenMutex ()
  {
    static std::mutex m;
    return m;
  }

  inline uint64_t xorshift64star (uint64_t& state)
  {
    if (state == 0) state = 0x9E3779B97F4A7C15ULL;
    uint64_t x = state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    state = x;
    return x * 0x2545F4914F6CDD1DULL;
  }

  // Uniform double in [0.0, 1.0)
  inline double uniform01 (uint64_t& state)
  {
    return static_cast<double> (xorshift64star (state) >> 11) * (1.0 / 9007199254740992.0);
  }

  std::string trimRight (char const* buf, std::size_t len)
  {
    std::size_t end = len;
    while (end > 0 && (buf[end - 1] == ' ' || buf[end - 1] == '\0'))
      {
        --end;
      }
    return std::string (buf, end);
  }

  void writeLe16 (std::ofstream& out, uint16_t v)
  {
    char b[2] = { static_cast<char> (v & 0xFFu), static_cast<char> ((v >> 8) & 0xFFu) };
    out.write (b, 2);
  }

  void writeLe32 (std::ofstream& out, uint32_t v)
  {
    char b[4] = {
      static_cast<char> (v & 0xFFu),
      static_cast<char> ((v >> 8) & 0xFFu),
      static_cast<char> ((v >> 16) & 0xFFu),
      static_cast<char> ((v >> 24) & 0xFFu)
    };
    out.write (b, 4);
  }
} // namespace

namespace omnijt
{

  TxGateDecision TxGateState::evaluate (int maxQsos, bool rxOnlyBuild) const
  {
    if (rxOnlyBuild)
      {
        return TxGateDecision::BlockedMultiStreamLock;
      }
    if (maxQsos <= 1)
      {
        return TxGateDecision::StockSingleStream;
      }
    if (clipFallbackActive)
      {
        return TxGateDecision::BlockedClipFallback;
      }
    if (maxQsos > MultiStreamTx::kMaxStreams)
      {
        return TxGateDecision::BlockedMultiStreamLock;
      }
    // alpha8: normal on-air multi-stream TX; dummy-load mode is only a bench option.
    return TxGateDecision::AllowMultiStream;
  }

  bool TxGateState::checkBufferAndLatchClip (MultiStreamTxResult const& result)
  {
    bool clipped = (result.clippedSamples > 0) || result.guardTripped;
    if (!clipped)
      {
        for (float s : result.waveFloat)
          {
            if (!std::isfinite (s) || std::abs (s) >= 1.0f)
              {
                clipped = true;
                break;
              }
          }
      }
    if (clipped)
      {
        clipFallbackActive = true;
        dummyLoadTestMode = false;
        return false;
      }
    if (!result.ok || result.waveFloat.empty ()
        || result.numStreams < 1 || result.numStreams > MultiStreamTx::kMaxStreams)
      {
        return false;
      }
    return true;
  }

  bool MultiStreamTx::isTxAllowed (bool txUnlockSetting)
  {
#if OMNIJT_RX_ONLY
    (void)txUnlockSetting;
    return false;
#else
    return txUnlockSetting;
#endif
  }

  int MultiStreamTx::computePendingXit (
    int txFreqHz, bool splitMode, bool simplex, bool superFox,
    bool vhfFeatures, std::string const& mode)
  {
    if (simplex || superFox) return 0;
    if (splitMode && (!vhfFeatures
                      || mode == "FT4" || mode == "FT2"
                      || mode == "FT8" || mode == "FST4"))
      {
        return (txFreqHz / 500) * 500 - 1500;
      }
    return 0;
  }

  std::vector<double> MultiStreamTx::defaultClusterOffsets (
    double baseFreqHz, int numStreams, TxMode mode, double customSpacingHz)
  {
    int const n = clampInt (numStreams, 1, kMaxStreams);
    double spacing = customSpacingHz;
    if (spacing <= 0.0)
      {
        spacing = (mode == TxMode::FT4) ? 100.0 : 60.0;
      }
    // G12: keep the cluster within a safe SSB passband [250, 2750 Hz] accounting
    // for the full signal bandwidth (~50 Hz FT8, ~90 Hz FT4) of the top stream so
    // the upper tones never roll off or cause passband-edge phase distortion.
    constexpr double kClusterLowerFloorHz = 250.0;
    constexpr double kClusterUpperCeilingHz = 2750.0;
    double const sigWidth = (mode == TxMode::FT4) ? 90.0 : 50.0;
    double const span = spacing * static_cast<double> (n - 1);
    double effectiveBase = std::max (kClusterLowerFloorHz, baseFreqHz);
    if (effectiveBase + span + sigWidth > kClusterUpperCeilingHz)
      {
        effectiveBase = std::max (kClusterLowerFloorHz, kClusterUpperCeilingHz - span - sigWidth);
      }
    std::vector<double> out;
    out.reserve (static_cast<std::size_t> (n));
    for (int i = 0; i < n; ++i)
      {
        out.push_back (effectiveBase + spacing * static_cast<double> (i));
      }
    return out;
  }

  double MultiStreamTx::constantPerStreamGain (int maxQsos, double targetPeakDbfs)
  {
    int const m = clampInt (maxQsos, 1, kMaxStreams);
    double const clampedDbfs = std::min (targetPeakDbfs, -0.1);
    double const targetPeak = std::pow (10.0, clampedDbfs / 20.0);
    return targetPeak / static_cast<double> (m);
  }

  int16_t MultiStreamTx::quantizeSampleTpdf (float sample, uint64_t& prngState)
  {
    if (prngState == 0) prngState = 0x5A17C0FFEE1234ULL;
    if (!std::isfinite (sample)) return 0;   // L1: NaN/Inf would make the int16 cast undefined
    double const scaled = static_cast<double> (sample) * 32767.0;
    double const dither = uniform01 (prngState) - uniform01 (prngState); // TPDF in (-1, 1) LSB
    double const q = std::round (scaled + dither);
    if (q >= 32767.0) return 32767;
    if (q <= -32768.0) return -32768;
    return static_cast<int16_t> (q);
  }

  int MultiStreamTx::quantizePcm16Tpdf (
    std::vector<float> const& input,
    std::vector<int16_t>& output,
    uint64_t seed)
  {
    uint64_t state = (seed == 0) ? 0x5A17C0FFEE1234ULL : seed;
    output.resize (input.size ());
    int clipped = 0;
    for (std::size_t i = 0; i < input.size (); ++i)
      {
        double const s = static_cast<double> (input[i]);
        if (!std::isfinite (s))   // L1
          {
            ++clipped;
            output[i] = 0;
            continue;
          }
        if (s > 1.0 || s < -1.0)
          {
            ++clipped;
          }
        double const scaled = s * 32767.0;
        double const dither = uniform01 (state) - uniform01 (state);
        double const q = std::round (scaled + dither);
        if (q > 32767.0)
          {
            output[i] = 32767;
          }
        else if (q < -32768.0)
          {
            output[i] = -32768;
          }
        else
          {
            output[i] = static_cast<int16_t> (q);
          }
      }
    return clipped;
  }

  MultiStreamTxResult MultiStreamTx::generate (
    std::vector<StreamSpec> const& streams,
    MultiStreamTxConfig const& config)
  {
    MultiStreamTxResult res;
    res.mode = config.mode;
    res.sampleRate = kSampleRate;
    res.maxQsos = clampInt (config.maxQsos, 1, kMaxStreams);

    if (streams.empty ())
      {
        res.error = "No streams specified";
        return res;
      }
    if (static_cast<int> (streams.size ()) > kMaxStreams)
      {
        res.error = "Too many streams (max 3)";
        return res;
      }
    if (static_cast<int> (streams.size ()) > res.maxQsos)
      {
        res.error = "Active stream count exceeds maxQsos";
        res.guardTripped = true;
        return res;
      }

    if (!std::isfinite (config.targetPeakDbfs))   // L1
      {
        res.error = "Non-finite target peak";
        return res;
      }
    double const clampedDbfs = std::min (config.targetPeakDbfs, -0.1);
    res.targetPeakLinear = std::pow (10.0, clampedDbfs / 20.0);
    // Constant per-stream level: fixed by maxQsos, NOT by active stream count.
    int levelDiv = res.maxQsos;
    if (config.levelDivisor >= 1 && config.levelDivisor <= kMaxStreams)
      {
        levelDiv = config.levelDivisor;
        // Peak bound: the divisor is never below the number of streams sent.
        if (levelDiv < static_cast<int> (streams.size ())) levelDiv = static_cast<int> (streams.size ());
      }
    res.perStreamGain = res.targetPeakLinear / static_cast<double> (levelDiv);
    res.perStreamPowerRelSingleDb = 20.0 * std::log10 (res.perStreamGain / res.targetPeakLinear);
    res.numStreams = static_cast<int> (streams.size ());

    int const nwave = (config.mode == TxMode::FT4) ? kFt4Samples : kFt8Samples;
    res.numSamples = nwave;

    std::vector<double> sumDouble (static_cast<std::size_t> (nwave), 0.0);
    std::vector<float> streamWave (static_cast<std::size_t> (nwave), 0.0f);
    std::vector<float> junkWave (static_cast<std::size_t> (nwave), 0.0f);

    res.messagesSent.reserve (streams.size ());
    res.freqsHz.reserve (streams.size ());

    {
      std::lock_guard<std::mutex> lock (fortranGenMutex ());
      for (auto const& spec : streams)
        {
          if (!std::isfinite (spec.freqHz) || spec.freqHz < 200.0 || spec.freqHz > 4500.0)   // L1
            {
              res.error = "Stream frequency out of valid audio passband (200..4500 Hz)";
              return res;
            }

          char msgBuf[37];
          char msgSentBuf[37];
          std::memset (msgBuf, ' ', sizeof (msgBuf));
          std::memset (msgSentBuf, ' ', sizeof (msgSentBuf));
          std::size_t const copyLen = std::min (spec.message.size (), sizeof (msgBuf));
          std::memcpy (msgBuf, spec.message.data (), copyLen);

          std::fill (streamWave.begin (), streamWave.end (), 0.0f);
          float fsample = static_cast<float> (kSampleRate);
          float f0 = static_cast<float> (spec.freqHz);
          int icmplx = 0;
          int nw = nwave;

          if (config.mode == TxMode::FT8)
            {
              int i3 = 0;
              int n3 = 0;
              char msgbits[77];
              int itone[kFt8Symbols];
              std::memset (msgbits, 0, sizeof (msgbits));
              std::memset (itone, 0, sizeof (itone));
              genft8_ (msgBuf, &i3, &n3, msgSentBuf, msgbits, itone, 37, 37);

              int nsym = kFt8Symbols;
              int nsps = kFt8Nsps;
              float bt = 2.0f;
              gen_ft8wave_ (itone, &nsym, &nsps, &bt, &fsample, &f0,
                            junkWave.data (), streamWave.data (), &icmplx, &nw);
            }
          else
            {
              int ichk = 0;
              char msgbits[77];
              int itone[kFt4Symbols];
              std::memset (msgbits, 0, sizeof (msgbits));
              std::memset (itone, 0, sizeof (itone));
              genft4_ (msgBuf, &ichk, msgSentBuf, msgbits, itone, 37, 37);

              int nsym = kFt4Symbols;
              int nsps = kFt4Nsps;
              gen_ft4wave_ (itone, &nsym, &nsps, &fsample, &f0,
                            junkWave.data (), streamWave.data (), &icmplx, &nw);
            }

          res.messagesSent.push_back (trimRight (msgSentBuf, sizeof (msgSentBuf)));
          res.freqsHz.push_back (spec.freqHz);

          double g = res.perStreamGain;
          if (config.streamScales.size () == streams.size ())
            {
              double scaleSum = 0.0;
              for (double sc : config.streamScales) scaleSum += sc;
              double const n = static_cast<double> (streams.size ());
              double scale = config.streamScales[res.messagesSent.size () - 1];
              if (!(scale > 0.0) || !std::isfinite (scale)) scale = 1.0;
              // Hold the amplitude total at the even split. Never raise it.
              if (scaleSum > n && scaleSum > 0.0) scale *= n / scaleSum;
              g *= scale;
            }
          for (int k = 0; k < nwave; ++k)
            {
              sumDouble[static_cast<std::size_t> (k)] +=
                g * static_cast<double> (streamWave[static_cast<std::size_t> (k)]);
            }
        }
    }

    // Measure peak and apply hard audio guard if anything ever exceeds targetPeakLinear.
    double maxAbs = 0.0;
    for (double v : sumDouble)
      {
        double const a = std::abs (v);
        if (a > maxAbs) maxAbs = a;
      }

    // Tolerance of 1e-4 for floating-point rounding on unit-amplitude sine.
    if (maxAbs > res.targetPeakLinear * 1.0001)
      {
        res.guardTripped = true;
        double const guardScale = res.targetPeakLinear / maxAbs;
        for (double& v : sumDouble)
          {
            v *= guardScale;
          }
        maxAbs = res.targetPeakLinear;
      }

    res.waveFloat.resize (static_cast<std::size_t> (nwave));
    double sumSq = 0.0;
    double floatPeak = 0.0;
    for (int k = 0; k < nwave; ++k)
      {
        float const f = static_cast<float> (sumDouble[static_cast<std::size_t> (k)]);
        res.waveFloat[static_cast<std::size_t> (k)] = f;
        double const d = static_cast<double> (f);
        sumSq += d * d;
        double const a = std::abs (d);
        if (a > floatPeak) floatPeak = a;
      }

    res.peakLinear = floatPeak;
    res.rmsLinear = std::sqrt (sumSq / static_cast<double> (nwave));
    res.peakDbfs = (res.peakLinear > 0.0) ? 20.0 * std::log10 (res.peakLinear) : -120.0;
    res.rmsDbfs = (res.rmsLinear > 0.0) ? 20.0 * std::log10 (res.rmsLinear) : -120.0;
    res.paprDb = res.peakDbfs - res.rmsDbfs;

    res.clippedSamples = quantizePcm16Tpdf (res.waveFloat, res.wavePcm16, config.ditherSeed);
    res.ok = true;
    return res;
  }

  bool MultiStreamTx::writeWav16 (
    std::string const& path,
    std::vector<int16_t> const& pcm,
    int sampleRate,
    std::string* errorOut)
  {
    std::ofstream out (path, std::ios::binary);
    if (!out)
      {
        if (errorOut) *errorOut = "Failed to open WAV for writing: " + path;
        return false;
      }

    uint32_t const numBytes = static_cast<uint32_t> (pcm.size () * sizeof (int16_t));
    uint32_t const chunkSize = 36u + numBytes;
    uint16_t const channels = 1;
    uint16_t const bitsPerSample = 16;
    uint32_t const byteRate = static_cast<uint32_t> (sampleRate) * channels * (bitsPerSample / 8u);
    uint16_t const blockAlign = channels * (bitsPerSample / 8u);

    out.write ("RIFF", 4);
    writeLe32 (out, chunkSize);
    out.write ("WAVE", 4);
    out.write ("fmt ", 4);
    writeLe32 (out, 16u);
    writeLe16 (out, 1u); // PCM
    writeLe16 (out, channels);
    writeLe32 (out, static_cast<uint32_t> (sampleRate));
    writeLe32 (out, byteRate);
    writeLe16 (out, blockAlign);
    writeLe16 (out, bitsPerSample);
    out.write ("data", 4);
    writeLe32 (out, numBytes);
    if (!pcm.empty ())
      {
        out.write (reinterpret_cast<char const*> (pcm.data ()), static_cast<std::streamsize> (numBytes));
      }

    if (!out.good ())
      {
        if (errorOut) *errorOut = "Write error while saving WAV: " + path;
        return false;
      }
    return true;
  }

  std::vector<int16_t> MultiStreamTx::downsample48kTo12kPcm16 (
    std::vector<float> const& wave48k,
    double startDelaySec,
    double totalPeriodSec,
    uint64_t ditherSeed)
  {
    // Design a 65-tap Blackman-windowed sinc low-pass filter at fc = 5000 Hz (fs = 48000 Hz)
    // to cleanly reject aliasing above 6 kHz before 4:1 decimation to 12 kHz.
    constexpr int kHalfTaps = 32;
    constexpr int kTaps = 2 * kHalfTaps + 1;
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kFc = 5000.0 / 48000.0;

    double h[kTaps];
    double hSum = 0.0;
    for (int i = 0; i < kTaps; ++i)
      {
        int const n = i - kHalfTaps;
        double const sinc = (n == 0)
          ? (2.0 * kFc)
          : (std::sin (2.0 * kPi * kFc * n) / (kPi * n));
        double const w = 0.42
          - 0.5 * std::cos (2.0 * kPi * i / (kTaps - 1))
          + 0.08 * std::cos (4.0 * kPi * i / (kTaps - 1));
        h[i] = sinc * w;
        hSum += h[i];
      }
    for (int i = 0; i < kTaps; ++i) h[i] /= hSum;

    int const nOut = std::max (1, static_cast<int> (std::round (totalPeriodSec * 12000.0)));
    int const delaySamples12k = std::max (0, static_cast<int> (std::round (startDelaySec * 12000.0)));
    int const nIn = static_cast<int> (wave48k.size ());
    int const nDecimated = nIn / 4;

    std::vector<float> outFloat (static_cast<std::size_t> (nOut), 0.0f);
    for (int m = 0; m < nDecimated; ++m)
      {
        int const dst = delaySamples12k + m;
        if (dst >= nOut) break;
        int const center = m * 4;
        double acc = 0.0;
        for (int t = 0; t < kTaps; ++t)
          {
            int const idx = center + (t - kHalfTaps);
            if (idx >= 0 && idx < nIn)
              {
                acc += h[t] * static_cast<double> (wave48k[static_cast<std::size_t> (idx)]);
              }
          }
        outFloat[static_cast<std::size_t> (dst)] = static_cast<float> (acc);
      }

    std::vector<int16_t> outPcm;
    quantizePcm16Tpdf (outFloat, outPcm, ditherSeed);
    return outPcm;
  }

  void MultiStreamTx::copyToFoxcomWave (
    MultiStreamTxResult const& result, float* foxcomWave, size_t maxLen)
  {
    if (!foxcomWave || maxLen == 0) return;
    size_t const n = std::min (result.waveFloat.size (), maxLen);
    if (n > 0)
      {
        std::memcpy (foxcomWave, result.waveFloat.data (), n * sizeof (float));
      }
    // Zero a small tail past the waveform (up to 48000 samples = 1 s) so Modulator
    // reads clean silence if it overshoots by a frame.
    size_t const tailEnd = std::min (maxLen, n + 48000u);
    if (tailEnd > n)
      {
        std::memset (foxcomWave + n, 0, (tailEnd - n) * sizeof (float));
      }
  }
} // namespace omnijt
