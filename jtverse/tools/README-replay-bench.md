# replay_bench: offline QSO-rate benchmark (TEST ONLY)

JTverse, GPL-3, derived from WSJT-X/WSJT-Z.

`replay_bench.cpp` replays Andrew's real ALL.TXT decode logs through the real
`MultiQsoSequencer` (the same Qt-free class MainWindow drives) and reports QSO
rate metrics for different alpha14 settings. It is a developer test tool:

- It lives in `omnijt/tools/` and is not part of any app target. It is not built
  into JTverse, has no UI, and never touches audio, CAT or the radio.
- It is not the in-app simulator Andrew removed. Nothing here ships.

## Build and run

```
cd <repo>
g++ -std=c++17 -O1 -I. -o /tmp/replay_bench omnijt/tools/replay_bench.cpp \
    omnijt/Alpha4Common.cpp omnijt/MultiQsoSequencer.cpp omnijt/ManualAdd.cpp
/tmp/replay_bench /workspace/kiwi-imd/logcheck [--trace] [--window=<substring>]
```

The log folder must hold `20m/ALL_tail.txt`, `20m/ALL_tail2.txt`, `ALL.TXT`,
`wsjtx.log`, `20m/events_20261230.jsonl` and `20m/events2.jsonl`.
`--trace` prints every period: RX decodes fed in, the next TX, and sequencer events.
`--window=` limits output to windows whose name contains the substring.

## What it does

1. **Parse.** Reads ALL.TXT lines for one dial frequency and mode (14.074 FT8,
   3.573 FT8) and groups Rx lines by 15 s period. Repeated lines from several
   decode passes are merged. A decode is marked *late* if its line was written
   after the next period's Tx line, or if it is a reply to K5PO and our next TX
   to that station repeated our previous message to it (behavioural test, because
   some late lines are written before the Tx line).
2. **Windows.** Each window is one band, one stretch, and one operating style:
   hunt (Auto Call) or run (Auto CQ), taken from what the real Tx lines show.
   Windows start on the RX period before their first TX so the first TX is decided.
3. **Drive the sequencer.** Uses the same entry points as MainWindow:
   `processPeriod` (early pass), `processLateDecode` (late pass),
   `noteMultiTransmission`, `processSingle`/`noteSingleTransmission` for Max QSOs 1,
   `manualAdd`, `dropSlot`, `activateWrapUp`. Priority order, 3 tries and the
   30-day dupe window match Andrew's ini. Dupes worked before a window starts come
   from `wsjtx.log` plus completed QSOs in the event logs.
4. **TX periods and parity.** A period is our TX period when it has the parity of
   the nearest real TX. If the real TX parity flips, slots are cleared (assumed
   operator reset). TX is held off only in a real pause (no logged TX within 60 s).
5. **Partner model.**
   - *Observed:* a station that called K5PO without being called is a caller at
     that time, whatever we do. A station's reply to our call is kept only if the
     replay sent that station the same kind of call the real log did. If the real
     log called it and got silence, silence stands.
   - *Assumed (counted as "assumed replies"):* if the replay calls a station
     differently than the real log did, the station is active within 60 s, and
     its logged behaviour shows it answers that kind of message, a reply is
     generated from its logged reply pattern. This is the counterfactual part.
6. **Max QSOs 1** uses an approximation of the stock single-QSO sequence in the
   harness around `processSingle`. Treat Max 1 numbers as indicative.

## Metrics

- **QSOs/h**: completed QSOs divided by window length.
- **Wasted TX periods**: TX periods with at least one directed message where none
  of the addressed stations replied in the next RX period. CQ-only periods are
  listed separately.
- **Avg periods/QSO**: from the period a station was picked to completion.
- **Callers seen/ignored/delayed**: stations that called K5PO; ignored = never
  answered by us in the window; delayed = answered later than the next TX period.
- **Assumed replies**: counterfactual replies generated (see above).

## Scenarios

| key | setting |
|---|---|
| a | alpha13: Answer stations calling me off, late-reply swap off, Max QSOs 2 |
| b | Answer stations calling me on, late swap off, Max QSOs 2 |
| c1 / c2 | late swap off / on, callers on, Max QSOs 2 |
| d1 / d2 / d3 | Max QSOs 1 / 2 / 3, alpha14 defaults (callers on, late swap on) |
| e | alpha14 defaults, Wrap Up pressed one period before window end |

The incident replay (DL8GG / M0UTD / VA3FDS, 20 m 14:35-14:38) is *guided*: after
each period, automatic picks the real next TX did not call are dropped and the
real logged picks are added with `manualAdd`, so the replay follows what Andrew
actually did.
