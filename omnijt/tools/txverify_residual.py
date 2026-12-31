#!/usr/bin/env python3
"""txverify: separate real spurs/IMD from the normal GFSK keying skirts.
Model = sum of single-stream references, each rendered at its stream frequency and
scaled to its stream amplitude (a linear superposition). Residual = actual - model.
Reports residual power in 50 Hz bands across 200-3000 Hz, dB relative to the weakest
stream, plus the worst residual line. Digital domain only.
usage: txverify_residual.py <wav-dir> <out-dir>"""
import csv, os, sys, wave
import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

wavdir, outdir = sys.argv[1:3]
FS = 48000

def read(p):
    w = wave.open(p)
    return np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float64) / 32768.0

man = {m["case"]: m for m in csv.DictReader(open(os.path.join(wavdir, "manifest.csv")))}
streams = {}
for r in csv.DictReader(open(os.path.join(wavdir, "streams.csv"))):
    streams.setdefault(r["case"], []).append(r)

def analytic(x):
    n = len(x); X = np.fft.fft(x); h = np.zeros(n)
    h[0] = 1; h[1:(n + 1) // 2] = 2
    if n % 2 == 0: h[n // 2] = 1
    return np.fft.ifft(X * h)

def shift(x, df):
    return np.real(analytic(x) * np.exp(2j * np.pi * df * np.arange(len(x)) / FS))

_rr = list(csv.DictReader(open(os.path.join(wavdir, "refs.csv"))))
refs = {(r["mode"], r["message"], float(r["freq_hz"])): read(os.path.join(wavdir, r["ref"] + "_48k.wav")) for r in _rr}
refamp = {"FT8": 0.89125094, "FT4": 0.89125094}

def psd(x, nfft=32768):
    win = np.blackman(nfft); acc = np.zeros(nfft // 2 + 1); k = 0
    for s in range(0, len(x) - nfft + 1, nfft // 2):
        acc += np.abs(np.fft.rfft(x[s:s + nfft] * win)) ** 2; k += 1
    return np.fft.rfftfreq(nfft, 1 / FS), acc / max(k, 1), win

def bandpow(f, P, lo, hi):
    m = (f >= lo) & (f < hi)
    return P[m].sum()

rows = []
plots = {}
for c, m in man.items():
    if m["group"] in ("swap",) or c.startswith("ref_"): continue
    x = read(os.path.join(wavdir, c + "_48k.wav"))
    mode = m["mode"]; ft4 = mode == "FT4"
    delay = 0.3 if ft4 else 0.5
    width = 90.0 if ft4 else 50.0
    ss = streams[c]

    model = np.zeros_like(x)
    amps = []
    for s in ss:
        a = float(s["amp"]) / refamp[mode]
        model += a * refs[(mode, s["message"], float(s["freq_hz"]))]
        amps.append(float(s["amp"]))
    a0, a1 = int((delay + 0.05) * FS), int((delay + (4.95 if ft4 else 12.55)) * FS)
    res = x[a0:a1] - model[a0:a1]
    f, P, win = psd(res)
    fx, Px, _ = psd(x[a0:a1])
    # weakest stream power: band power of its occupied band in the actual signal
    sp = [bandpow(fx, Px, float(s["freq_hz"]) - 2, float(s["freq_hz"]) + width + 2) for s in ss]
    weakest = min(sp)
    # residual in 50 Hz bands, 200..3000
    worst = (-999, 0)
    for lo in np.arange(200, 3000, 25):
        r = 10 * np.log10(bandpow(f, P, lo, lo + 50) / weakest + 1e-300)
        if r > worst[0]: worst = (r, lo)
    # worst residual line: peak bin, expressed as tone power relative to weakest stream.
    # calibrate bin->tone using window: a tone's power = sum over main lobe. Use 8-bin sum.
    mm = (f >= 200) & (f <= 3000)
    ii = np.where(mm)[0]
    pk = max(ii, key=lambda i: P[i])
    tone = P[max(0, pk - 6):pk + 7].sum()
    line = 10 * np.log10(tone / weakest + 1e-300)
    # total residual power 200-3000 vs weakest
    tot = 10 * np.log10(bandpow(f, P, 200, 3000) / weakest + 1e-300)
    # skirt level: actual signal, worst 50 Hz band outside occupied bands (with 0 guard)
    rows.append(dict(case=c, mode=mode, streams=len(ss), worst_resid_50hz_dbc=worst[0], band_lo_hz=worst[1],
                     worst_resid_line_dbc=line, line_hz=f[pk], total_resid_200_3000_dbc=tot,
                     resid_rms_dbfs=20 * np.log10(np.sqrt(np.mean(res ** 2)) + 1e-300)))
    plots[c] = (f, P, Px, weakest)

with open(os.path.join(outdir, "spectrum_residual.csv"), "w", newline="") as fh:
    w = csv.DictWriter(fh, fieldnames=list(rows[0].keys())); w.writeheader()
    for r in rows:
        w.writerow({k: (f"{v:.2f}" if isinstance(v, float) else v) for k, v in r.items()})
for r in rows:
    print(f'{r["case"]:32s} worst50Hz {r["worst_resid_50hz_dbc"]:8.2f} @ {r["band_lo_hz"]:6.0f}  line {r["worst_resid_line_dbc"]:8.2f} @ {r["line_hz"]:7.1f}  total {r["total_resid_200_3000_dbc"]:8.2f}')

def plot(cases, fname, title):
    plt.figure(figsize=(10, 5.5))
    for c in cases:
        f, P, Px, weakest = plots[c]
        mm = (f >= 0) & (f <= 3500)
        plt.plot(f[mm], 10 * np.log10(Px[mm] / weakest + 1e-300), lw=0.7, label=c + " signal")
    for c in cases:
        f, P, Px, weakest = plots[c]
        mm = (f >= 0) & (f <= 3500)
        plt.plot(f[mm], 10 * np.log10(P[mm] / weakest + 1e-300), lw=0.6, ls=":", label=c + " residual vs linear model")
    plt.axhline(-80, color="r", ls="--", lw=0.8, label="-80 dBc")
    plt.ylim(-170, 10); plt.xlim(0, 3500)
    plt.xlabel("Audio frequency (Hz)"); plt.ylabel("PSD, dB relative to weakest stream")
    plt.title(title + "\n(digital domain, 48 kHz Modulator playback samples)")
    plt.legend(fontsize=6, loc="lower left", ncol=2); plt.grid(alpha=0.3); plt.tight_layout()
    plt.savefig(os.path.join(outdir, fname), dpi=110); plt.close()

plot(["ft8_1stream_even", "ft8_2stream_even", "ft8_3stream_even"], "spectrum_even_1_2_3.png", "FT8 even levels, 1/2/3 streams")
plot(["ft8_slot3od_2streams_div2", "ft8_slot3od_2streams_div3_hold", "ft8_slot3od_3streams_div3"], "spectrum_slot3_on_demand.png", "Slot 3 on demand levels")
plot(["comp2_weak_low_1p5db", "comp2_weak_low_3db", "comp2_weak_high_1p5db", "comp2_weak_high_3db"], "spectrum_comp2.png", "Compensation, 2 streams, both orientations")
plot(["comp3_weak_low_1p5db", "comp3_weak_low_3db", "comp3_weak_high_1p5db", "comp3_weak_high_3db"], "spectrum_comp3.png", "Compensation, 3 streams, both orientations")
plot(["ft8_3stream_tight60"], "spectrum_tight60.png", "3-stream cluster, tightest clear-spot spacing (60 Hz)")
plot(["ft4_1stream_even", "ft4_2stream_even", "ft4_3stream_even"], "spectrum_ft4.png", "FT4, 1, 2 and 3 streams")
