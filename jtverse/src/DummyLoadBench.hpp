// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// DummyLoadBench (alpha7): pure logic for the dummy-load bench extras.
// Bench TX attenuation, stream-count selector, dummy-load WAV names, the
// dummyload_log.csv format, and the two-tone bench generator.
// Everything here is only used while dummy-load test mode is on.

#ifndef OMNIJT_DUMMY_LOAD_BENCH_HPP_
#define OMNIJT_DUMMY_LOAD_BENCH_HPP_

#include "jtverse/src/MultiStreamTx.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace omnijt
{
  // Pwr slider units are tenths of a dB of attenuation (0..450 = 0..-45.0 dB).
  constexpr int kSliderUnitsPerDb = 10;
  constexpr int kSliderMaxUnits = 450;
  constexpr int kBenchExtraAttenDb = 6;

  // Bench attenuation. Never persisted. While inactive, the slider holds the
  // normal-mode value. On activation the normal value is captured and the
  // slider moves to normal + 6 dB attenuation (clamped to the slider maximum).
  // On deactivation the captured normal value is returned exactly.
  struct BenchPowerState
  {
    bool active {false};
    int normalUnits {0};   // captured normal-mode slider value
    int benchUnits {0};    // current bench slider value

    // Returns the slider value to apply. Re-entering while active is a no-op.
    int activate (int currentSliderUnits);
    // Returns the slider value to restore (the captured normal value).
    int deactivate ();
    // Slider moved (user or band memory). Returns the slider value that should
    // actually be applied, and whether the caller must undo a programmatic set.
    void noteSliderChanged (int sliderUnits);
    // Value that represents normal mode, for saving settings.
    int persistableUnits (int currentSliderUnits) const
    {
      return active ? normalUnits : currentSliderUnits;
    }
    double benchAttenDb () const { return benchUnits / double (kSliderUnitsPerDb); }
  };

  // Stream-count selector: 1..3, capped at 3.
  int clampStreamSelector (int selector);
  // min(selector, maxQsos, activeSlots), each clamped to 1..3; 0 if activeSlots <= 0.
  int effectiveStreamCount (int selector, int maxQsos, int activeSlots);

  // "dl_20261229T203015Z_3st_att-12dB.wav" or "dl_..._2tone_att-12dB.wav".
  std::string dummyLoadWavName (int64_t utcSec, int streams, double benchAttenDb, bool twoTone);
  std::string utcStampIso (int64_t utcSec);   // 20261229T203015Z

  struct DummyLoadLogRow
  {
    int64_t utcSec {0};
    std::string band;
    int64_t dialHz {0};
    std::vector<double> offsetsHz;
    int streams {0};
    std::string kind;          // "fsk" or "2tone"
    double peakDbfs {-120.0};
    double perStreamDb {0.0};
    double benchAttenDb {0.0};
    std::string clipResult;    // "ok" or "clip"
  };
  std::string dummyLoadCsvHeader ();
  std::string dummyLoadCsvLine (DummyLoadLogRow const& row);

  // Two equal tones at f1 and f2 Hz, summed and scaled so the summed peak is
  // targetPeakDbfs (-1 dBFS), with raised-cosine ramps, TPDF-dithered to PCM16.
  MultiStreamTxResult generateTwoTone (
    double f1Hz = 1500.0, double f2Hz = 1560.0,
    double durationSec = 4.0, double targetPeakDbfs = -1.0, bool ramps = true,
    uint64_t ditherSeed = 0x5A17C0FFEE1234ULL);

  // Flags read by Modulator on the audio thread.
  void setTwoTonePlayback (bool on, int loopSamples);
  bool twoTonePlaybackActive ();
  int twoToneLoopSamples ();
}
#endif
