# Offline TX audio verification

JTverse is GPL-3.0-or-later and derived from WSJT-X/WSJT-Z. These tools render and analyze WAV files only; they do not open a radio or an audio device.

Run from the repository root. The Python tools need NumPy and Matplotlib. For a Windows `jt9.exe`, the decode tools use Wine; set `WINEPREFIX` as needed.

```sh
python3 omnijt/tools/build_slot3_render.py /tmp/txverify-build txverify_render
/tmp/txverify-build/txverify_render /tmp/txverify/wav
python3 omnijt/tools/txverify_decode.py /tmp/txverify/wav /path/to/jt9 /tmp/txverify/clean_decode.csv
python3 omnijt/tools/txverify_spectrum.py /tmp/txverify/wav /tmp/txverify
python3 omnijt/tools/txverify_skirts.py /tmp/txverify/wav /tmp/txverify/spectrum_skirts.csv
python3 omnijt/tools/txverify_residual.py /tmp/txverify/wav /tmp/txverify
python3 omnijt/tools/txverify_clicks.py /tmp/txverify/wav /tmp/txverify
python3 omnijt/tools/txverify_noise.py /tmp/txverify/wav /path/to/jt9 /tmp/txverify/noise_decode.csv 10
python3 omnijt/tools/txverify_noise_summary.py /tmp/txverify
python3 omnijt/tools/txverify_fixed_noise.py /tmp/txverify/wav /path/to/jt9 /tmp/txverify 10
```

Both spectral scripts write the `spectrum_*.png` plots; the last one run determines the plotted content.
`txverify_noise.py` sets the noise separately for each stream so that the stream under test has the requested SNR.
`txverify_fixed_noise.py` uses the same noise level for Max 1, 2 and 3.
