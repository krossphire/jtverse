#!/usr/bin/env python3
"""txverify: clean loopback decode of rendered TX periods with jt9 (stock decoder).
usage: txverify_decode.py <wav-dir> <jt9-exe> <out-csv>"""
import csv, os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

wavdir, jt9, outcsv = sys.argv[1:4]
man = list(csv.DictReader(open(os.path.join(wavdir, "manifest.csv"))))
streams = {}
for r in csv.DictReader(open(os.path.join(wavdir, "streams.csv"))):
    streams.setdefault(r["case"], []).append(r)

def run(case, mode):
    d = tempfile.mkdtemp(prefix="txv_")
    name = "000000_000000.wav"
    shutil.copy(os.path.join(wavdir, case + "_12k.wav"), os.path.join(d, name))
    args = ["-8"] if mode == "FT8" else ["-5"]
    period = "15" if mode == "FT8" else "7.5"
    env = dict(os.environ, WINEDEBUG="-all")
    cmd = (["wine", jt9] if jt9.endswith(".exe") else [jt9]) + args + ["-d", "3", "-p", period, name]
    with tempfile.TemporaryFile(mode="w+", encoding="utf-8", errors="replace") as capture:
        subprocess.run(cmd, cwd=d, env=env, stdin=subprocess.DEVNULL,
                              stdout=capture, stderr=subprocess.DEVNULL, text=True, timeout=60, check=True)
        capture.seek(0)
        out = capture.read()
    shutil.rmtree(d, ignore_errors=True)
    dec = []
    for line in out.splitlines():
        if line.startswith("<DecodeFinished>") or not line.strip():
            continue
        m = re.match(r"\s*\d{4,6}\s+(-?\d+)\s+(-?[\d.]+)\s+(\d+)\s+\S\s+(.*)", line)
        if m:
            dec.append((int(m.group(1)), float(m.group(2)), int(m.group(3)), m.group(4).strip()))
        else:
            dec.append((None, None, None, line.strip()))
    return case, dec

jobs = [(m["case"], m["mode"]) for m in man if m["decode"] == "1"]
with ThreadPoolExecutor(6) as ex:
    results = dict(ex.map(lambda j: run(*j), jobs))

rows = []
for case, mode in jobs:
    exp = streams.get(case, [])
    dec = results[case]
    msgs = [d[3] for d in dec]
    found, missing, dup = 0, [], []
    for s in exp:
        c = msgs.count(s["message"])
        if c == 1: found += 1
        elif c == 0: missing.append(s["message"])
        else: dup.append(s["message"])
    phantom = [m for m in msgs if m not in [s["message"] for s in exp]]
    snr = ";".join(str(d[0]) for d in dec)
    rows.append(dict(case=case, mode=mode, expected=len(exp), decoded=len(dec), exact_once=found,
                     missing=";".join(missing), duplicates=";".join(dup), phantom=";".join(phantom),
                     decoded_snr=snr,
                     decoded_msgs=" | ".join(f"{d[2]}:{d[3]}" for d in dec)))
with open(outcsv, "w", newline="") as f:
    w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
    w.writeheader(); w.writerows(rows)
for r in rows:
    ok = r["exact_once"] == r["expected"] and not r["phantom"] and not r["duplicates"]
    print(("OK  " if ok else "FAIL"), r["case"], r["expected"], r["decoded"], r["decoded_snr"], r["phantom"], r["missing"])
