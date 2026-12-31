// -*- Mode: C++ -*-
//
// JTverse — Multi-QSO fork of WSJT-Z (WSJT-X 3.0.0)
// Copyright (C) 2026 Andrew Holmes (K5PO) and contributors.
//
// This file is part of JTverse and is licensed under the GNU General Public
// License v3.0 or later (GPL-3.0-or-later). See COPYING for details.
//
// MultiStreamTx: clean multi-stream FT8/FT4 TX waveform generator.
// Generates 1..3 simultaneous streams using WSJT-X's Gaussian-smoothed GFSK
// generators (gen_ft8wave / gen_ft4wave with envelope ramps), sums in double
// precision, applies constant per-stream scaling determined by Max QSOs and
// target peak headroom (default -1 dBFS), and applies TPDF dither when
// quantizing to 16-bit PCM.

#ifndef OMNIJT_MULTI_STREAM_TX_HPP_
#define OMNIJT_MULTI_STREAM_TX_HPP_

#include <cstdint>
#include <string>
#include <vector>

namespace omnijt
{
  enum class TxMode
  {
    FT8,
    FT4
  };

  struct StreamSpec
  {
    StreamSpec () = default;
    StreamSpec (std::string msg, double fHz) : message (std::move (msg)), freqHz (fHz) {}
    std::string message;   // FT8/FT4 message text (up to 37 chars)
    double freqHz {1500.0}; // Audio offset in Hz
  };

  struct MultiStreamTxConfig
  {
    TxMode mode {TxMode::FT8};
    int maxQsos {1};                    // 1..3; sets constant per-stream amplitude
    double targetPeakDbfs {-1.0};       // Peak headroom target (default -1.0 dBFS)
    // tweaks: per-stream level divisor override (0 = use maxQsos). Used by
    // "Open slot 3 only when needed": 2 while at most 2 streams go out at Max QSOs 3.
    int levelDivisor {0};
    // Report compensation: amplitude of each stream relative to the even split.
    // Empty means exact parity. The generator holds the sum of these scales at
    // the stream count, so the amplitude total matches the even split.
    std::vector<double> streamScales;
    double clusterSpacingHz {60.0};     // Default tight cluster spacing (Hz)
    uint64_t ditherSeed {0x5A17C0FFEE1234ULL}; // Deterministic TPDF seed (0 -> default)
    // Future TX unlock setting (default OFF). Has NO effect when compiled with
    // OMNIJT_RX_ONLY=1; only gates TX when a future build compiles OMNIJT_RX_ONLY=0.
    bool txUnlockSetting {false};
  };

  struct MultiStreamTxResult
  {
    bool ok {false};
    std::string error;

    TxMode mode {TxMode::FT8};
    int sampleRate {48000};
    int numSamples {0};
    int numStreams {0};
    int maxQsos {1};

    double targetPeakLinear {0.0};
    double perStreamGain {0.0};         // Constant per-stream linear amplitude
    double perStreamPowerRelSingleDb {0.0}; // 20*log10(perStreamGain / targetPeakLinear)

    double peakLinear {0.0};
    double peakDbfs {-120.0};
    double rmsLinear {0.0};             // RMS over active waveform samples
    double rmsDbfs {-120.0};
    double paprDb {0.0};                // Crest factor: peakDbfs - rmsDbfs

    int clippedSamples {0};
    bool guardTripped {false};          // Audio guard tripped (exceeded headroom)

    std::vector<std::string> messagesSent;
    std::vector<double> freqsHz;
    std::vector<float> waveFloat;       // 48 kHz mono float [-1, 1]
    std::vector<int16_t> wavePcm16;     // 48 kHz mono 16-bit PCM (TPDF-dithered)
  };


  enum class TxGateDecision
  {
    StockSingleStream,      // Max QSOs == 1 -> normal stock WSJT-Z single-stream TX
    AllowMultiStream,       // Max QSOs 2..3, !clipFallback, !OMNIJT_RX_ONLY (normal or dummy-load mode)
    BlockedMultiStreamLock, // OMNIJT_RX_ONLY or more than 3 streams -> block TX
    BlockedClipFallback     // Digital clip occurred earlier in session -> forced 1-stream fallback
  };

  struct TxGateState
  {
    bool dummyLoadTestMode {false};   // Never persisted; OFF at every launch
    bool clipFallbackActive {false};  // Latches true for rest of session on any clipped sample

    TxGateDecision evaluate (int maxQsos, bool rxOnlyBuild
#if OMNIJT_RX_ONLY
                             = true
#else
                             = false
#endif
                             ) const;

    // Enforce stream count cap (<= 3) and digital clip guard.
    // On any clipped sample or guard trip, latches clipFallbackActive = true
    // and clears dummyLoadTestMode = false for the rest of the session.
    // Returns true only when the buffer is safe to transmit.
    bool checkBufferAndLatchClip (MultiStreamTxResult const& result);
  };

  class MultiStreamTx
  {
  public:
    static constexpr int kSampleRate = 48000;
    static constexpr int kMaxStreams = 3;
    static constexpr int kFt8Symbols = 79;
    static constexpr int kFt8Nsps = 4 * 1920; // 7680 samples/symbol at 48 kHz
    static constexpr int kFt8Samples = kFt8Symbols * kFt8Nsps; // 606720 (12.64 s)
    static constexpr int kFt4Symbols = 103;
    static constexpr int kFt4Nsps = 4 * 576;  // 2304 samples/symbol at 48 kHz
    static constexpr int kFt4Samples = (kFt4Symbols + 2) * kFt4Nsps; // 241920 (5.04 s)

    // Sentinel toneSpacing value for Modulator::readData to play a precomputed
    // MultiStreamTx waveform from foxcom_.wave with TPDF dithering and guard.
    static constexpr double kModulatorToneSpacingSentinel = -4.0;

    // Compile-time + runtime TX gate. Always false when OMNIJT_RX_ONLY is ON.
    static bool isTxAllowed (bool txUnlockSetting);

    // Compute the XIT offset (Hz) that MainWindow::setXIT() will apply for a
    // given TxFreq spinbox value, without touching the rig.
    static int computePendingXit (
      int txFreqHz, bool splitMode, bool simplex, bool superFox,
      bool vhfFeatures, std::string const& mode);

    // Default tight-cluster audio offsets for N streams (1..3) starting at baseFreqHz.
    // FT8 default spacing: 60 Hz (Fox-like tight cluster); FT4 default spacing: 100 Hz.
    static std::vector<double> defaultClusterOffsets (
      double baseFreqHz, int numStreams, TxMode mode, double customSpacingHz = 0.0);

    // Constant per-stream linear amplitude for a given maxQsos (1..3) and headroom.
    static double constantPerStreamGain (int maxQsos, double targetPeakDbfs);

    // Generate summed multi-stream FT8 or FT4 waveform.
    static MultiStreamTxResult generate (
      std::vector<StreamSpec> const& streams,
      MultiStreamTxConfig const& config);

    // Quantize float buffer [-1, 1] to 16-bit signed PCM with TPDF dither.
    // Returns number of samples that would have exceeded +/-1.0 before clamping.
    static int quantizePcm16Tpdf (
      std::vector<float> const& input,
      std::vector<int16_t>& output,
      uint64_t seed);

    // Single-sample TPDF dither quantizer for Modulator::readData playback.
    static int16_t quantizeSampleTpdf (float sample, uint64_t& prngState);

    // Write a 16-bit mono PCM WAV file (standard RIFF/WAVE).
    static bool writeWav16 (
      std::string const& path,
      std::vector<int16_t> const& pcm,
      int sampleRate = kSampleRate,
      std::string* errorOut = nullptr);

    // Downsample 48 kHz mono float buffer by 4x to 12 kHz 16-bit PCM WAV
    // (with windowed-sinc anti-alias low-pass filter and optional period padding)
    // for jt9 offline decode verification.
    static std::vector<int16_t> downsample48kTo12kPcm16 (
      std::vector<float> const& wave48k,
      double startDelaySec,
      double totalPeriodSec,
      uint64_t ditherSeed = 0x123456789ABCDEF0ULL);

    // Copy generated waveform into WSJT-X's global foxcom_.wave buffer (zeroing tail)
    // so Modulator::readData can play it when m_toneSpacing < 0.
    // Only compiled/linked when WSJT-X commons.h / foxcom_ is present.
    static void copyToFoxcomWave (MultiStreamTxResult const& result, float* foxcomWave, size_t maxLen);
  };
} // namespace omnijt

#endif // OMNIJT_MULTI_STREAM_TX_HPP_
