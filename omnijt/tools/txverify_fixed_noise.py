#!/usr/bin/env python3
"""txverify: compare Max 1/2/3 at the same receiver noise.
The noise level is set so that a full-level single stream of the same mode has the
given SNR in 2500 Hz. Multi-stream cases receive the same noise level, so each
stream's SNR falls by its actual level reduction. All streams of a period are
decoded together.
usage: txverify_fixed_noise.py <wav-dir> <jt9> <out-dir> [seeds]
"""
import csv, os, re, subprocess, sys, tempfile, wave
import numpy as np
from concurrent.futures import ThreadPoolExecutor
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

wavdir, jt9, outdir = sys.argv[1:4]
seeds = int(sys.argv[4]) if len(sys.argv) > 4 else 10
os.makedirs(outdir, exist_ok=True)
SNRS = [-10, -15, -18, -20]
man = {m["case"]: m for m in csv.DictReader(open(os.path.join(wavdir, "manifest.csv")))}
streams = {}
for r in csv.DictReader(open(os.path.join(wavdir, "streams.csv"))):
    streams.setdefault(r["case"], []).append(r)

def read(c):
    with wave.open(os.path.join(wavdir, c + "_12k.wav")) as w:
        return np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float64) / 32768.0, w.getframerate()

def active(c, x, sr):
    t0, t1 = (0.3, 5.34) if man[c]["mode"] == "FT4" else (0.5, 13.14)
    return x[int(round(t0 * sr)):int(round(t1 * sr))]

def stream_power(c, i):
    """Active-period power of one stream, estimated from its amplitude in the manifest."""
    a = float(streams[c][i]["amp"])
    return a * a / 2.0

cases = [f"{mode}_{n}stream_even" for mode in ("ft8", "ft4") for n in (1, 2, 3)]

def run(j):
    c, snr, k = j
    x, sr = read(c)
    mode = man[c]["mode"]
    base = c[:3] + "_1stream_even"
    p1 = stream_power(base, 0)
    var = p1 / 10 ** (snr / 10.0) * (sr / 2) / 2500.0
    rng = np.random.default_rng([12345, -snr, k, 0 if mode == "FT8" else 1])
    y = x + rng.normal(0.0, np.sqrt(var), len(x))
    # Scale signal and noise together to avoid 16-bit clipping without changing SNR.
    peak = np.abs(y).max()
    if peak > 0:
        y *= 0.8 / peak
    clipped = int(np.sum(np.abs(y) >= 1.0))
    with tempfile.TemporaryDirectory(prefix="txvf_") as d:
        with wave.open(os.path.join(d, "000000_000000.wav"), "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(sr)
            w.writeframes(np.clip(np.round(y * 32768.0), -32768, 32767).astype("<i2").tobytes())
        cmd = (["wine", jt9] if jt9.endswith(".exe") else [jt9]) + ["-8" if mode == "FT8" else "-5"]
        cmd += ["-d", "3", "-p", "15" if mode == "FT8" else "7.5", "000000_000000.wav"]
        with tempfile.TemporaryFile(mode="w+", encoding="utf-8", errors="replace") as capture:
            subprocess.run(cmd, cwd=d, env=dict(os.environ, WINEDEBUG="-all"), stdin=subprocess.DEVNULL,
                           stdout=capture, stderr=subprocess.STDOUT, text=True, timeout=60, check=True)
            capture.seek(0)
            out = capture.read()
    msgs = []
    for line in out.splitlines():
        m = re.match(r"\s*\d{4,6}\s+(-?\d+)\s+(-?[\d.]+)\s+(\d+)\s+\S\s+(.*)", line)
        if m:
            msgs.append(m.group(4).strip())
    exp = [s["message"] for s in streams[c]]
    return [dict(case=c, mode=mode, stream=i, single_stream_snr=snr,
                 stream_snr=f"{snr + 10*np.log10(stream_power(c,i)/p1):.2f}", seed=k,
                 decoded=int(msg in msgs), phantom=";".join(m for m in msgs if m not in exp),
                 noise_clipped=clipped) for i, msg in enumerate(exp)]

jobs = [(c, s, k) for c in cases for s in SNRS for k in range(seeds)]
with ThreadPoolExecutor(6) as ex:
    rows = [r for result in ex.map(run, jobs) for r in result]
with open(os.path.join(outdir, "noise_fixed.csv"), "w", newline="") as f:
    w = csv.DictWriter(f, fieldnames=list(rows[0].keys())); w.writeheader(); w.writerows(rows)

summary = []
for c in cases:
    for i in range(len(streams[c])):
        for s in SNRS:
            rr = [r for r in rows if r["case"] == c and r["stream"] == i and r["single_stream_snr"] == s]
            summary.append(dict(case=c, stream=i, single_stream_snr=s, stream_snr=rr[0]["stream_snr"],
                                decoded=sum(r["decoded"] for r in rr), trials=len(rr)))
with open(os.path.join(outdir, "noise_fixed_summary.csv"), "w", newline="") as f:
    w = csv.DictWriter(f, fieldnames=list(summary[0].keys())); w.writeheader(); w.writerows(summary)

fig, axes = plt.subplots(1, 2, figsize=(11, 4.5), sharey=True)
for ax, mode in zip(axes, ("ft8", "ft4")):
    for n in (1, 2, 3):
        c = f"{mode}_{n}stream_even"
        ys = []
        for s in SNRS:
            rr = [r for r in rows if r["case"] == c and r["single_stream_snr"] == s]
            ys.append(100 * sum(r["decoded"] for r in rr) / len(rr))
        ax.plot(SNRS, ys, marker="o", label=f"Max {n}")
    ax.set_title(mode.upper()); ax.invert_xaxis(); ax.grid(alpha=0.3); ax.legend()
    ax.set_xlabel("SNR in 2500 Hz of a full-level single stream (dB)")
axes[0].set_ylabel("Per-stream decode rate (%)")
fig.suptitle(f"jt9 decode rate with the same noise level for Max 1, 2 and 3 ({seeds} seeds)")
plt.tight_layout(); plt.savefig(os.path.join(outdir, "decode_rate_fixed_noise.png"), dpi=110)
print(len(jobs), "decodes")
