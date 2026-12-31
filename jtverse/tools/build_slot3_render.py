#!/usr/bin/env python3
# Build omnijt/tools/slot3_render on Linux with the real WSJT-Z Fortran generators.
# usage: python3 omnijt/tools/build_slot3_render.py [build-dir]
import re, subprocess, sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
lib = root / "lib"
build = Path(sys.argv[1] if len(sys.argv) > 1 else "/tmp/jtverse-slot3-render").resolve()
build.mkdir(parents=True, exist_ok=True)
tool = sys.argv[2] if len(sys.argv) > 2 else "slot3_render"

texts = {}
for p in sorted(lib.rglob("*")):
    if p.suffix in (".f90", ".f") and "ft8var" not in p.parts:
        texts[str(p)] = p.read_text(errors="ignore")

modules, procs = {}, {}
for f, t in texts.items():
    for m in re.findall(r"(?im)^\s*module\s+(?!procedure|function|subroutine)(\w+)", t):
        modules.setdefault(m.lower(), f)
    for m in re.findall(r"(?im)^\s*(?:[a-z][\w* ]*?\s+)?(?:subroutine|function)\s+(\w+)", t):
        if m.lower() != "end":
            procs.setdefault(m.lower(), f)

incs = [lib, lib/"ft8", lib/"ft4", lib/"77bit", build]
objs, seen = [], set()

def add(f):
    if f in seen:
        return
    seen.add(f)
    for use in re.findall(r"(?im)^\s*use\s+(?:::\s*)?(\w+)", texts[f]):
        u = use.lower()
        if u in modules and modules[u] != f:
            add(modules[u])
    obj = build / (str(len(objs)) + "_" + Path(f).name + ".o")
    cmd = ["gfortran", "-c", "-O1", "-ffree-line-length-none", "-fallow-argument-mismatch",
           "-std=legacy", f, "-o", str(obj), "-J", str(build)]
    for i in incs:
        cmd += ["-I", str(i)]
    r = subprocess.run(cmd, cwd=build, capture_output=True, text=True)
    if r.returncode:
        sys.exit(" ".join(cmd) + "\n" + r.stderr)
    objs.append(str(obj))

for rel in ["timer_module.f90", "ft2/gfsk_pulse.f90", "ft8/genft8.f90", "ft4/genft4.f90",
            "ft8/gen_ft8wave.f90", "ft4/gen_ft4wave.f90"]:
    add(str(lib/rel))

sources = [f"jtverse/tools/{tool}.cpp", "jtverse/src/MultiStreamTx.cpp", "jtverse/src/MultiQsoSequencer.cpp",
           "jtverse/src/ManualAdd.cpp", "jtverse/src/DuplicateRules.cpp", "lib/crc14.cpp"]
cxx = ["g++", "-std=c++17", "-O1", "-I", str(root), "-I", str(root/"jtverse")]

# crc14.cpp uses Boost. If Boost is not installed system-wide, allow
# BOOST_INCLUDE=<dir>, or use a small equivalent implementation for this
# offline renderer only.
import os
if os.environ.get("BOOST_INCLUDE"):
    cxx += ["-I", os.environ["BOOST_INCLUDE"]]
elif subprocess.run(cxx + ["-E", "-x", "c++", "-"], input="#include <boost/crc.hpp>\n",
                    text=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode:
    shim = build / "boost-compat" / "boost"
    shim.mkdir(parents=True, exist_ok=True)
    (shim / "config.hpp").write_text("#pragma once\n")
    (shim / "crc.hpp").write_text("""#pragma once
#include <cstddef>
namespace boost {
template <std::size_t Bits, unsigned long Poly>
unsigned long augmented_crc (void const* buffer, std::size_t n)
{
  auto const* b = static_cast<unsigned char const*>(buffer);
  unsigned long rem = 0;
  unsigned long const mask = (1UL << Bits) - 1;
  unsigned long const top = 1UL << (Bits - 1);
  for (std::size_t i = 0; i < n; ++i)
    for (int bit = 7; bit >= 0; --bit)
      {
        bool const carry = (rem & top) != 0;
        rem = ((rem << 1) | ((b[i] >> bit) & 1)) & mask;
        if (carry) rem ^= Poly;
      }
  return rem;
}
}
""")
    cxx += ["-I", str(shim.parent)]

cpp_objs = []
for s in sources:
    obj = str(build / ("cpp_" + Path(s).stem + ".o"))
    subprocess.run(cxx + ["-c", str(root/s), "-o", obj], check=True)
    cpp_objs.append(obj)

exe = build / tool
for attempt in range(100):
    cmd = cxx + cpp_objs + objs + ["-lgfortran", "-lquadmath", "-pthread", "-o", str(exe)]
    r = subprocess.run(cmd, cwd=build, capture_output=True, text=True)
    if r.returncode == 0:
        print(exe)
        sys.exit(0)
    missing = set(re.findall(r"undefined reference to .([^']+)'", r.stderr))
    added = False
    for sym in sorted(missing):
        m = re.match(r"__(\w+?)_MOD_(\w+)", sym)
        if m:
            f = procs.get(m.group(2).lower()) or modules.get(m.group(1).lower())
        else:
            f = procs.get(sym.rstrip("_").lower())
        if f and f not in seen:
            add(f)
            added = True
    if not added:
        sys.exit(r.stderr)
sys.exit("too many dependency rounds")
