#!/usr/bin/env python3
"""txverify: AWGN decode-rate test. For every stream of every case, add white noise
so that THAT stream sits at a target SNR in 2500 Hz, decode with jt9, and compare
with a lone stream at the same level. SNR labels here use each stream's band power averaged over the whole period,
including the silent parts. For a same-noise comparison between Max 1, 2 and 3,
use txverify_fixed_noise.py.
usage: txverify_noise.py <wav-dir> <jt9> <out-csv> [seeds]"""
import zlib, csv, os, re, shutil, subprocess, sys, tempfile, wave
import numpy as np
from concurrent.futures import ThreadPoolExecutor

wavdir, jt9, outcsv = sys.argv[1:4]
seeds = int(sys.argv[4]) if len(sys.argv) > 4 else 10
SNRS = [-10, -15, -18, -20, -22]

def read(p):
    w = wave.open(p); n = w.getnframes(); sr = w.getframerate()
    x = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float64) / 32768.0
    return x, sr

def write(p, x, sr):
    y = np.clip(np.round(x * 32768.0), -32768, 32767).astype("<i2")
    w = wave.open(p, "wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(sr)
    w.writeframes(y.tobytes()); w.close()

man = {m["case"]: m for m in csv.DictReader(open(os.path.join(wavdir, "manifest.csv")))}
streams = {}
for r in csv.DictReader(open(os.path.join(wavdir, "streams.csv"))):
    streams.setdefault(r["case"], []).append(r)

only = sys.argv[5] if len(sys.argv) > 5 else ""
cases = [c for c in man if man[c]["decode"] == "1" and man[c]["group"] != "seq" and (c.startswith(only) if only else not c.startswith("msgref"))]

def stream_power(x, sr, f0, width, t0, t1):
    """Power of one stream: FFT bins within [f0-3, f0+width+3] over the active part."""
    seg = x[int(t0 * sr):int(t1 * sr)]
    X = np.fft.rfft(seg * np.hanning(len(seg)))
    fr = np.fft.rfftfreq(len(seg), 1 / sr)
    # window power correction cancels in ratios; absolute not needed except vs noise.
    P = np.abs(X) ** 2
    m = (fr >= f0 - 3) & (fr <= f0 + width + 3)
    return P[m].sum(), np.hanning(len(seg))

def decode(path, mode):
    d = os.path.dirname(path)
    args = ["-8"] if mode == "FT8" else ["-5"]
    period = "15" if mode == "FT8" else "7.5"
    cmd = (["wine", jt9] if jt9.endswith(".exe") else [jt9]) + args + ["-d", "3", "-p", period, os.path.basename(path)]
    with tempfile.TemporaryFile(mode="w+", encoding="utf-8", errors="replace") as capture:
        subprocess.run(cmd, cwd=d, env=dict(os.environ, WINEDEBUG="-all"), stdin=subprocess.DEVNULL,
                              stdout=capture, stderr=subprocess.STDOUT, text=True, timeout=60, check=True)
        capture.seek(0)
        out = capture.read()
    msgs = []
    for line in out.splitlines():
        m = re.match(r"\s*\d{4,6}\s+(-?\d+)\s+(-?[\d.]+)\s+(\d+)\s+\S\s+(.*)", line)
        if m: msgs.append(m.group(4).strip())
    return msgs

jobs = []
meta = {}
for c in cases:
    x, sr = read(os.path.join(wavdir, c + "_12k.wav"))
    ft4 = man[c]["mode"] == "FT4"
    t0, t1 = (0.3, 5.34) if ft4 else (0.5, 13.14)
    width = 90.0 if ft4 else 50.0
    nper = len(x) / sr
    nyq = sr / 2
    for s in streams[c]:
        f0 = float(s["freq_hz"])
        # measure stream power via narrow-band filtering in time domain (Parseval on full file)
        X = np.fft.rfft(x); fr = np.fft.rfftfreq(len(x), 1 / sr)
        m = (fr >= f0 - 3) & (fr <= f0 + width + 3)
        Ps = 2.0 * (np.abs(X[m]) ** 2).sum() / len(x) ** 2
        meta[(c, s["idx"])] = Ps
        for snr in SNRS:
            # noise variance over 0..Nyquist; in 2500 Hz: var * 2500/nyq
            Pn = Ps / 10 ** (snr / 10.0)
            var = Pn * nyq / 2500.0
            for k in range(seeds):
                jobs.append((c, s["idx"], s["message"], snr, k, var, man[c]["mode"]))

def run(j):
    c, idx, msg, snr, k, var, mode = j
    x, sr = read(os.path.join(wavdir, c + "_12k.wav"))
    rng = np.random.default_rng(zlib.crc32((c + idx).encode()) ^ (k * 7919 + int(-snr) * 104729))
    y = x + rng.normal(0.0, np.sqrt(var), len(x))
    d = tempfile.mkdtemp(prefix="txvn_")
    p = os.path.join(d, "000000_000000.wav")
    write(p, y, sr)
    msgs = decode(p, mode)
    shutil.rmtree(d, ignore_errors=True)
    exp = [s["message"] for s in streams[c]]
    phantom = [m for m in msgs if m not in exp]
    return dict(case=c, stream=idx, message=msg, snr=snr, seed=k, decoded=int(msg in msgs),
                count=msgs.count(msg), phantom=";".join(phantom), n_decoded=len(msgs))

with ThreadPoolExecutor(8) as ex:
    rows = list(ex.map(run, jobs))
with open(outcsv, "w", newline="") as f:
    w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
    w.writeheader(); w.writerows(rows)
with open(outcsv.replace(".csv", "_power.csv"), "w") as f:
    f.write("case,stream,power\n")
    for (c, i), p in meta.items(): f.write(f"{c},{i},{p:.6e}\n")
print(len(rows), "decodes")
