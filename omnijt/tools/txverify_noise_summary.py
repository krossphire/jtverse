#!/usr/bin/env python3
"""Summarize noise_decode.csv: decode rate per stream vs lone-stream reference at the same level.
usage: txverify_noise_summary.py <dir>"""
import csv, os, sys
from collections import defaultdict
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

d = sys.argv[1]
rows = list(csv.DictReader(open(os.path.join(d, "noise_decode.csv"))))
streams = defaultdict(list)
for r in csv.DictReader(open(os.path.join(d, "wav", "streams.csv"))):
    streams[r["case"]].append(r)
man = {m["case"]: m for m in csv.DictReader(open(os.path.join(d, "wav", "manifest.csv")))}

agg = defaultdict(lambda: [0, 0, 0])  # decoded, trials, phantom trials
for r in rows:
    k = (r["case"], r["stream"], int(r["snr"]))
    agg[k][0] += int(r["decoded"]); agg[k][1] += 1
    agg[k][2] += 1 if r["phantom"] else 0

def ref_for(case, stream):
    mode = man[case]["mode"]
    amp = float(streams[case][int(stream)]["amp"])
    if mode == "FT4":
        return "ft4_1stream_even" if amp > 0.6 else "ft4_1stream_max2level"
    if amp > 0.6: return "ft8_1stream_even"
    if amp > 0.35: return "ft8_1stream_max2level"
    return "ft8_1stream_max3level"

SNRS = [-10, -15, -18, -20, -22]
out = []
for (c, s, snr), (ok, n, ph) in sorted(agg.items()):
    ref = ref_for(c, s)
    rok, rn, _ = agg.get((ref, "0", snr), (0, 0, 0))
    out.append(dict(case=c, stream=s, message=streams[c][int(s)]["message"], amp_dbfs=streams[c][int(s)]["amp_dbfs"],
                    snr=snr, decoded=ok, trials=n, rate=ok / n, ref=ref, ref_rate=(rok / rn if rn else float("nan")),
                    phantom_trials=ph))
with open(os.path.join(d, "noise_summary.csv"), "w", newline="") as f:
    w = csv.DictWriter(f, fieldnames=list(out[0].keys())); w.writeheader()
    for r in out:
        w.writerow({k: (f"{v:.2f}" if isinstance(v, float) else v) for k, v in r.items()})

# print table: rows = case/stream, columns SNR: rate (ref rate)
tab = defaultdict(dict)
for r in out:
    tab[(r["case"], r["stream"], r["ref"])][r["snr"]] = (r["rate"], r["ref_rate"], r["phantom_trials"])
print("case stream ref | " + " | ".join(str(s) for s in SNRS))
for k, v in tab.items():
    print(f"{k[0]} [{k[1]}] ref={k[2]} | " + " | ".join(f"{v[s][0]:.1f} ({v[s][1]:.1f})" + (f" p{v[s][2]}" if v[s][2] else "") for s in SNRS))

# chart: decode rate vs SNR for key cases, with references
fig, axes = plt.subplots(1, 3, figsize=(15, 5), sharey=True)
groups = [
    ("Even levels", ["ft8_1stream_even", "ft8_2stream_even", "ft8_3stream_even", "ft8_1stream_max2level", "ft8_1stream_max3level", "ft8_3stream_tight60"]),
    ("Slot 3 on demand", ["ft8_slot3od_2streams_div2", "ft8_slot3od_2streams_div3_hold", "ft8_slot3od_3streams_div3"]),
    ("Compensation and FT4", ["comp2_weak_low_1p5db", "comp2_weak_low_3db", "comp3_weak_high_3db", "ft4_2stream_even", "ft4_1stream_max2level"]),
]
for ax, (title, cs) in zip(axes, groups):
    for c in cs:
        for s in range(len(streams[c])):
            ys = [tab[(c, str(s), ref_for(c, str(s)))][x][0] for x in SNRS]
            ax.plot(SNRS, ys, marker="o", ms=3, lw=1, label=f"{c} [{s}]")
    for ref in (["ft8_1stream_max2level", "ft8_1stream_max3level"] if title != "Compensation and FT4" else ["ft8_1stream_max2level"]):
        ys = [tab[(ref, "0", ref_for(ref, "0"))][x][0] for x in SNRS]
    ax.set_title(title); ax.set_xlabel("Stream SNR in 2500 Hz (dB)"); ax.grid(alpha=0.3); ax.legend(fontsize=6)
    ax.invert_xaxis()
axes[0].set_ylabel("Decode rate (10 seeds)")
fig.suptitle("jt9 decode rate per stream vs per-stream SNR (digital domain, added white noise)")
plt.tight_layout(); plt.savefig(os.path.join(d, "decode_rate_vs_snr.png"), dpi=110)
