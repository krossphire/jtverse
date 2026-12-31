#!/usr/bin/env python3
"""txverify: spectrum outside the streams' occupied bands, digital domain.
For each case, Welch PSD (Blackman, 32768) of the 48 kHz playback samples.
Reports, relative to the WEAKEST stream's occupied-band power:
  skirt_near  : worst 50 Hz-band level in the 5..25 Hz just outside the cluster edges
                (normal GFSK keying skirts, present on a single stream too)
  beyond_25   : worst 50 Hz-band level more than 25 Hz outside every stream's occupied band
  beyond_50   : same, more than 50 Hz outside
  imd_spots   : level in 50 Hz bands centred on the 3rd-order product frequencies
                (2fi-fj, fi+fj-fk) that fall inside 200-3000 Hz and outside the streams
usage: txverify_skirts.py <wav-dir> <out-csv>"""
import csv, os, sys, itertools, wave
import numpy as np

wavdir, outcsv = sys.argv[1:3]
FS = 48000

def read(p):
    w = wave.open(p)
    return np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float64) / 32768.0

man = {m["case"]: m for m in csv.DictReader(open(os.path.join(wavdir, "manifest.csv")))}
streams = {}
for r in csv.DictReader(open(os.path.join(wavdir, "streams.csv"))):
    streams.setdefault(r["case"], []).append(r)

def welch(x, nfft=32768):
    win = np.blackman(nfft); acc = np.zeros(nfft // 2 + 1); k = 0
    for s in range(0, len(x) - nfft + 1, nfft // 2):
        acc += np.abs(np.fft.rfft(x[s:s + nfft] * win)) ** 2; k += 1
    return np.fft.rfftfreq(nfft, 1 / FS), acc / k

def bp(f, P, lo, hi):
    m = (f >= lo) & (f < hi)
    return P[m].sum()

def db(r): return 10 * np.log10(max(r, 1e-300))

rows = []
for c, m in man.items():
    if c.startswith("ref_") or m["group"] == "swap":
        continue
    x = read(os.path.join(wavdir, c + "_48k.wav"))
    ft4 = m["mode"] == "FT4"
    delay = 0.3 if ft4 else 0.5
    width = 90.0 if ft4 else 50.0
    seg = x[int((delay + 0.3) * FS):int((delay + (4.7 if ft4 else 12.3)) * FS)]
    f, P = welch(seg)
    ss = streams[c]
    bands = [(float(s["freq_hz"]), float(s["freq_hz"]) + width) for s in ss]
    sp = [bp(f, P, lo - 2, hi + 2) for lo, hi in bands]
    weakest = min(sp)
    def dist_outside(fr):
        d = 1e9
        for lo, hi in bands:
            if lo <= fr <= hi: return -1
            d = min(d, lo - fr if fr < lo else fr - hi)
        return d
    def worst(min_d, max_d=1e9):
        best = (-999, 0)
        for lo in np.arange(200, 3000, 5):
            centre = lo + 25
            # band must be entirely between min_d and max_d outside
            ds = [dist_outside(fr) for fr in np.linspace(lo, lo + 50, 11)]
            if min(ds) < min_d or min(ds) < 0 or min(ds) > max_d:
                continue
            r = db(bp(f, P, lo, lo + 50) / weakest)
            if r > best[0]: best = (r, lo)
        return best
    near = worst(5, 25)
    b25 = worst(25)
    b50 = worst(50)
    # IMD spot frequencies, using tone centres (f0 + width/2)
    centres = [lo + width / 2 for lo, hi in bands]
    spots = set()
    n = len(centres)
    for i in range(n):
        for j in range(n):
            if i != j: spots.add(round(2 * centres[i] - centres[j], 1))
    for i, j, k in itertools.permutations(range(n), 3):
        spots.add(round(centres[i] + centres[j] - centres[k], 1))
    imd = (-999, 0)
    for s in sorted(spots):
        if s < 200 or s > 3000 or dist_outside(s) < 25:
            continue
        r = db(bp(f, P, s - 25, s + 25) / weakest)
        if r > imd[0]: imd = (r, s)
    peak = np.abs(x).max()
    rows.append(dict(case=c, mode=m["mode"], streams=len(ss),
                     weakest_stream_rel_db=";".join(f"{db(p / weakest):.2f}" for p in sp),
                     skirt_5_25_dbc=near[0], skirt_hz=near[1], beyond_25_dbc=b25[0], beyond_25_hz=b25[1],
                     beyond_50_dbc=b50[0], beyond_50_hz=b50[1],
                     imd_spot_dbc=imd[0] if imd[0] > -998 else float("nan"), imd_spot_hz=imd[1],
                     peak=peak, clipped=int((np.abs(x) >= 32767 / 32768).sum())))
with open(outcsv, "w", newline="") as fh:
    w = csv.DictWriter(fh, fieldnames=list(rows[0].keys())); w.writeheader()
    for r in rows:
        w.writerow({k: (f"{v:.2f}" if isinstance(v, float) else v) for k, v in r.items()})
for r in rows:
    print(f'{r["case"]:30s} skirt5-25 {r["skirt_5_25_dbc"]:7.1f}  >25Hz {r["beyond_25_dbc"]:7.1f} @{r["beyond_25_hz"]:5.0f}  >50Hz {r["beyond_50_dbc"]:7.1f} @{r["beyond_50_hz"]:5.0f}  imd {r["imd_spot_dbc"]:7.1f} @{r["imd_spot_hz"]:5.0f}  peak {r["peak"]:.6f} clip {r["clipped"]}  streams {r["weakest_stream_rel_db"]}')
