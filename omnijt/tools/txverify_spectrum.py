#!/usr/bin/env python3
"""txverify: digital-domain spectrum, spur and click analysis of rendered 48 kHz TX audio.
usage: txverify_spectrum.py <wav-dir> <out-dir>"""
import csv, os, sys, wave
import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

wavdir, outdir = sys.argv[1:3]
os.makedirs(outdir, exist_ok=True)
FS = 48000
TARGET = 0.891251

def read(p):
    w = wave.open(p); n = w.getnframes(); sr = w.getframerate()
    return np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float64) / 32768.0, sr

man = {m["case"]: m for m in csv.DictReader(open(os.path.join(wavdir, "manifest.csv")))}
streams = {}
for r in csv.DictReader(open(os.path.join(wavdir, "streams.csv"))):
    streams.setdefault(r["case"], []).append(r)

def welch(x, nfft=65536):
    win = np.blackman(nfft)
    step = nfft // 2
    acc = np.zeros(nfft // 2 + 1); k = 0
    for s in range(0, len(x) - nfft + 1, step):
        acc += np.abs(np.fft.rfft(x[s:s + nfft] * win)) ** 2; k += 1
    if k == 0:
        seg = np.zeros(nfft); seg[:len(x)] = x[:nfft]
        acc = np.abs(np.fft.rfft(seg * win)) ** 2; k = 1
    f = np.fft.rfftfreq(nfft, 1 / FS)
    return f, acc / k, win

def tone_power(x, f0):
    """Power of a sine at f0 by least squares over x."""
    t = np.arange(len(x)) / FS
    A = np.vstack([np.cos(2 * np.pi * f0 * t), np.sin(2 * np.pi * f0 * t)]).T
    c, *_ = np.linalg.lstsq(A, x, rcond=None)
    return 0.5 * (c[0] ** 2 + c[1] ** 2)

def db(p): return 10 * np.log10(max(p, 1e-300))

def spur_analysis(case):
    x, sr = read(os.path.join(wavdir, case + "_48k.wav"))
    mode = man[case]["mode"]
    ft4 = mode == "FT4"
    delay = 0.3 if ft4 else 0.5
    width = 90.0 if ft4 else 50.0
    active = x[int((delay + 0.3) * sr):int((delay + (4.7 if ft4 else 12.3)) * sr)]
    ss = streams[case]
    freqs = [float(s["freq_hz"]) for s in ss]
    # weakest stream power: integrate its occupied band in the PSD
    f, P, win = welch(active)
    df = f[1] - f[0]
    def band_power(lo, hi):
        m = (f >= lo) & (f <= hi)
        return P[m].sum()
    sp = [band_power(fr - 2, fr + width + 2) for fr in freqs]
    weakest = min(sp)
    # exclude each stream's occupied band plus 5 Hz guard for GFSK skirts
    guard = 5.0
    mask = (f >= 200) & (f <= 3000)
    for fr in freqs:
        mask &= ~((f >= fr - guard) & (f <= fr + width + guard))
    idx = np.where(mask)[0]
    # spur level: power in a tone-equivalent bin group. Use peak bin converted to
    # sinusoid power: for a sinusoid, power spreads over the window main lobe.
    # Calibrate with the weakest stream's carrier: peak bin of its strongest tone vs band power.
    # Simpler: sum power in a 6 Hz sliding band around each candidate bin, compare to weakest stream band power.
    best = (-999, 0)
    wbins = int(round(6.0 / df))
    for i in idx:
        lo, hi = max(0, i - wbins // 2), i + wbins // 2 + 1
        p = P[lo:hi].sum()
        # only count if it is a local maximum
        if P[i] < P[max(0, i - 1)] or P[i] < P[min(len(P) - 1, i + 1)]:
            continue
        # skip if the 6 Hz band overlaps an excluded region
        if not mask[lo:hi].all():
            continue
        r = db(p / weakest)
        if r > best[0]:
            best = (r, f[i])
    # noise floor estimate: median PSD in mask, converted to 6 Hz band
    floor = db(np.median(P[idx]) * wbins / weakest)
    peak = np.abs(x).max()
    clip = int(((x >= 32767 / 32768) | (x <= -1)).sum())
    return dict(case=case, mode=mode, streams=len(ss), worst_spur_dbc=best[0], spur_hz=best[1],
                floor_dbc=floor, peak=peak, peak_vs_target_db=20 * np.log10(peak / TARGET), clipped=clip,
                stream_rel_db=";".join(f"{db(p / weakest):.2f}" for p in sp)), (f, P, weakest, freqs, width)

rows = []
spectra = {}
for c in man:
    if c.startswith("ref_") or c.startswith("msgref_"):
        continue
    r, s = spur_analysis(c)
    rows.append(r); spectra[c] = s
with open(os.path.join(outdir, "spectrum_spurs.csv"), "w", newline="") as fh:
    w = csv.DictWriter(fh, fieldnames=list(rows[0].keys())); w.writeheader()
    for r in rows:
        w.writerow({k: (f"{v:.2f}" if isinstance(v, float) else v) for k, v in r.items()})
for r in rows:
    print(f'{r["case"]:32s} spur {r["worst_spur_dbc"]:7.2f} dBc @ {r["spur_hz"]:7.1f} Hz  floor {r["floor_dbc"]:7.2f}  peak {r["peak"]:.6f} clip {r["clipped"]}  streams {r["stream_rel_db"]}')

def plot(cases, fname, title):
    plt.figure(figsize=(10, 5.5))
    for c in cases:
        f, P, weakest, freqs, width = spectra[c]
        m = (f >= 0) & (f <= 3500)
        plt.plot(f[m], 10 * np.log10(P[m] / weakest + 1e-300), lw=0.7, label=c)
    f, P, weakest, freqs, width = spectra[cases[0]]
    for fr in freqs:
        plt.axvspan(fr, fr + width, color="grey", alpha=0.12)
    plt.axhline(-80, color="r", ls="--", lw=0.8, label="-80 dBc reference")
    plt.ylim(-160, 10); plt.xlim(0, 3500)
    plt.xlabel("Audio frequency (Hz)"); plt.ylabel("PSD, dB relative to weakest stream (band power)")
    plt.title(title + "\n(digital domain, 48 kHz playback samples; shaded = stream occupied bands)")
    plt.legend(fontsize=7, loc="lower left"); plt.grid(alpha=0.3); plt.tight_layout()
    plt.savefig(os.path.join(outdir, fname), dpi=110); plt.close()

plot(["ft8_1stream_even", "ft8_2stream_even", "ft8_3stream_even"], "spectrum_even_1_2_3.png", "FT8 even levels, 1/2/3 streams")
plot(["ft8_slot3od_2streams_div2", "ft8_slot3od_2streams_div3_hold", "ft8_slot3od_3streams_div3"], "spectrum_slot3_on_demand.png", "Slot 3 on demand levels")
plot(["comp2_weak_low_1p5db", "comp2_weak_low_3db", "comp2_weak_high_1p5db", "comp2_weak_high_3db"], "spectrum_comp2.png", "Compensation, 2 streams, both orientations")
plot(["comp3_weak_low_1p5db", "comp3_weak_low_3db", "comp3_weak_high_1p5db", "comp3_weak_high_3db"], "spectrum_comp3.png", "Compensation, 3 streams, both orientations")
plot(["ft8_3stream_tight60"], "spectrum_tight60.png", "3-stream cluster, tightest clear-spot spacing (60 Hz)")
plot(["ft4_1stream_even", "ft4_2stream_even", "ft4_3stream_even"], "spectrum_ft4.png", "FT4, 1, 2 and 3 streams")
