#!/usr/bin/env python3
"""txverify: click / transient check at TX start, TX end, late-swap fades and late start.
Digital domain, 48 kHz Modulator playback samples.

A step discontinuity spreads energy across the whole band. Metric: brick-wall
high-pass above 3500 Hz (nothing legitimate lives there: FT8/FT4 streams sit at
250-2750 Hz), then the peak high-passed amplitude within +-15 ms of each event,
in dB relative to the period's steady-signal peak. Compared with the same
measure on the steady part of the signal and with synthetic step clicks.
usage: txverify_clicks.py <wav-dir> <out-dir>"""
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

def hp(x, fc=3500.0):
    X = np.fft.rfft(x); f = np.fft.rfftfreq(len(x), 1 / FS)
    X[f < fc] = 0
    return np.fft.irfft(X, len(x))

def db(v): return 20 * np.log10(max(v, 1e-15))

rows = []
def check(case, x, label, t, ref_peak, steady_hp, span=0.015):
    h = hp(x)
    a, b = int((t - span) * FS), int((t + span) * FS)
    pk = np.abs(h[max(a, 0):b]).max()
    d = np.abs(np.diff(x[max(a, 0):b])).max()
    rows.append(dict(case=case, event=label, t_s=round(t, 4), hp_peak_rel_signal_db=db(pk / ref_peak),
                     steady_hp_peak_rel_signal_db=db(steady_hp / ref_peak), max_step_near_event=d))

for c, m in man.items():
    if c.startswith("ref_") or c.startswith("msgref_"):
        continue
    x = read(os.path.join(wavdir, c + "_48k.wav"))
    ft4 = m["mode"] == "FT4"
    delay = 0.3 if ft4 else 0.5
    wl = 5.04 if ft4 else 12.64
    ref_peak = np.abs(x).max()
    h = hp(x)
    s0, s1 = (delay + 1.0, delay + wl - 1.0) if m["group"] != "swap" else (3.0, 12.0)
    steady_hp = np.abs(h[int(s0 * FS):int(s1 * FS)]).max()
    steady_step = np.abs(np.diff(x[int(s0 * FS):int(s1 * FS)])).max()
    evs = [("TX start", delay), ("TX end", delay + wl)]
    if c == "lateswap_2to3": evs.append(("late swap 2->3 (10 ms fade out/in)", 1.5))
    if c == "lateswap_2to3_righold": evs.append(("late swap with 50 ms rig hold", 1.5))
    if c == "latestart_3stream": evs = [("late start (10 ms fade-in)", 1.0), ("TX end", delay + wl)]
    for lab, t in evs:
        if lab == "late swap with 50 ms rig hold":
            check(c, x, lab, t + 0.05, ref_peak, steady_hp, span=0.07)
            rows[-1]["t_s"] = t
        else:
            check(c, x, lab, t, ref_peak, steady_hp)
        rows[-1]["steady_max_step"] = steady_step

# synthetic click references
x = read(os.path.join(wavdir, "ft8_3stream_even_48k.wav"))
ref_peak = np.abs(x).max(); h = hp(x)
steady_hp = np.abs(h[int(3 * FS):int(12 * FS)]).max()
for st in (0.01, 0.001, 0.0001):
    y = x.copy(); y[int(6 * FS):] += st
    check("ft8_3stream_even", y, f"synthetic step of {st * 100:g}% full scale", 6.0, ref_peak, steady_hp)
    rows[-1]["steady_max_step"] = np.abs(np.diff(x[int(3 * FS):int(12 * FS)])).max()

with open(os.path.join(outdir, "clicks.csv"), "w", newline="") as fh:
    w = csv.DictWriter(fh, fieldnames=list(rows[0].keys())); w.writeheader()
    for r in rows:
        w.writerow({k: (f"{v:.2f}" if isinstance(v, float) else v) for k, v in r.items()})
for r in rows:
    print(f'{r["case"]:28s} {r["event"]:36s} t={r["t_s"]:7.3f} hp peak {r["hp_peak_rel_signal_db"]:8.2f} dB  steady {r["steady_hp_peak_rel_signal_db"]:8.2f}  step {r["max_step_near_event"]:.4f} steady step {r["steady_max_step"]:.4f}')

fig, axes = plt.subplots(3, 1, figsize=(10, 9))
for ax, (c, t0) in zip(axes, [("lateswap_2to3", 1.5), ("lateswap_2to3_righold", 1.5), ("latestart_3stream", 1.0)]):
    x = read(os.path.join(wavdir, c + "_48k.wav")); h = hp(x)
    tt = np.arange(len(x)) / FS
    mm = (tt > t0 - 0.08) & (tt < t0 + 0.12)
    ax.plot(tt[mm], x[mm], lw=0.4, label="playback samples")
    ax.plot(tt[mm], h[mm] * 100, lw=0.6, color="r", label="high-pass >3500 Hz, x100")
    ax.set_title(c + " (digital domain)"); ax.legend(fontsize=7, loc="upper right"); ax.grid(alpha=0.3)
axes[-1].set_xlabel("Time in period (s)")
plt.tight_layout(); plt.savefig(os.path.join(outdir, "clicks_late_swap.png"), dpi=110)

# boundary timelines: envelope of the slot-3 and compensation sequences
fig, axes = plt.subplots(2, 1, figsize=(11, 6))
for ax, nm in zip(axes, ["seq_slot3_timeline", "seq_comp_timeline"]):
    x = read(os.path.join(wavdir, nm + "_48k.wav"))
    blk = 480
    n = len(x) // blk
    env = np.abs(x[:n * blk]).reshape(n, blk).max(axis=1)
    ax.plot(np.arange(n) * blk / FS, env, lw=0.6)
    ax.axhline(0.891251, color="r", ls="--", lw=0.8, label="targetPeak 0.891251")
    ax.set_title(nm + " envelope (10 ms blocks, digital domain)"); ax.set_ylabel("peak"); ax.legend(fontsize=7)
axes[-1].set_xlabel("Time (s), TX periods alternate with silent RX periods")
plt.tight_layout(); plt.savefig(os.path.join(outdir, "sequence_envelopes.png"), dpi=110)
