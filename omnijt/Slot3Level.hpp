// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// tweaks: "Open slot 3 only when needed" (opt-in, default off).
//
// When on and Max QSOs is 3, the per-stream level is the 2-stream value
// (targetPeak/2, -6.02 dB) while at most 2 streams go out. When a third stream
// is actually in the waveform built for a TX period, all streams use the
// 3-stream value (targetPeak/3, -9.54 dB). The divisor is decided only when a
// TX period's waveform is built (period boundary) and is stored in that
// period's TX config, so the late-swap and retune paths reuse it unchanged.
// After slot 3 stops being used, the 3-stream level is held for at least
// kHoldPeriods more TX periods, and while a third station is still waiting.

#ifndef OMNIJT_SLOT3_LEVEL_HPP_
#define OMNIJT_SLOT3_LEVEL_HPP_

namespace omnijt {

class Slot3LevelSchedule
{
public:
  static constexpr int kHoldPeriods = 2;

  // Decide the divisor for the TX period whose waveform is being built now.
  // streams: streams in that waveform. thirdWaiting: a caller or wanted CQ is
  // waiting that would take slot 3. Returns 2 or 3 when the option applies,
  // otherwise maxQsos (today's constant targetPeak/maxQsos).
  int decideAtPeriodStart (bool enabled, int maxQsos, int streams, bool thirdWaiting)
  {
    if (!enabled || maxQsos != 3)
      {
        reset ();
        m_divisor = maxQsos < 1 ? 1 : maxQsos;
        return m_divisor;
      }
    if (streams >= 3)
      {
        m_at3 = true;
        m_hold = kHoldPeriods;
      }
    else if (m_at3)
      {
        if (thirdWaiting)
          {
            m_hold = kHoldPeriods;   // a third station is still waiting: stay at 3
          }
        else if (m_hold > 0)
          {
            --m_hold;
          }
        else
          {
            m_at3 = false;
          }
      }
    m_divisor = m_at3 ? 3 : 2;
    // Peak bound: never send 3 streams at the 2-stream level.
    if (streams > m_divisor) m_divisor = streams;
    return m_divisor;
  }

  int divisor () const { return m_divisor; }
  bool atThreeStreamLevel () const { return m_at3; }
  void reset () { m_at3 = false; m_hold = 0; m_divisor = 0; }

private:
  bool m_at3 {false};
  int m_hold {0};
  int m_divisor {0};
};

} // namespace omnijt

#endif
