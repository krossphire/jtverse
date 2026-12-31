#!/usr/bin/env python3
"""Assemble the portable Windows zip used by JTverse releases."""
import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
from pathlib import Path
import zipfile

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent


def read(path):
    return path.read_text(encoding="utf-8-sig")


def metadata():
    cmake = read(ROOT / "jtverse/cmake/jtverse.cmake")
    values = {}
    for key in ("JTVERSE_APP_NAME", "JTVERSE_VERSION"):
        m = re.search(r'^set\s*\(\s*' + key + r'\s+"([^"]+)"', cmake, re.M)
        if not m:
            raise SystemExit(f"Cannot find {key} in jtverse/cmake/jtverse.cmake")
        values[key] = m.group(1)
    app, version = values["JTVERSE_APP_NAME"], values["JTVERSE_VERSION"]
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", app + version):
        raise SystemExit("Invalid application name or version")
    if os.environ.get("GITHUB_REF_TYPE") == "tag":
        tag = os.environ.get("GITHUB_REF_NAME", "")
        if tag != "v" + version:
            raise SystemExit(f"Tag {tag!r} does not match CMake version v{version}")
    return app, version, f"{app}-{version}-win64"


def jtverse_readme(version):
    text = read(ROOT / "jtverse/docs/README.md").replace("\r\n", "\n")
    m = re.search(r"<!-- jtverse:start -->\n(.*?)<!-- jtverse:end -->", text, re.S)
    if not m:
        raise SystemExit("README.md is missing the JTverse section markers")
    body = m.group(1).rstrip() + "\n"
    if not body.startswith(f"# JTverse {version} "):
        raise SystemExit(f"README.md heading does not match version {version}; update README.md")
    return body


def pe_imports(path):
    data = path.read_bytes()
    if data[:2] != b"MZ":
        raise SystemExit(f"Not a PE file: {path}")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise SystemExit(f"Invalid PE signature: {path}")
    sections = struct.unpack_from("<H", data, pe + 6)[0]
    opt_size = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    dirs = opt + (112 if magic == 0x20B else 96)
    import_rva, import_size = struct.unpack_from("<II", data, dirs + 8)
    if not import_rva:
        return []
    table = opt + opt_size

    def offset(rva):
        for i in range(sections):
            s = table + i * 40
            vsize, va, rawsize, raw = struct.unpack_from("<IIII", data, s + 8)
            if va <= rva < va + max(vsize, rawsize):
                return raw + rva - va
        raise SystemExit(f"Cannot map RVA {rva:#x} in {path}")

    result = []
    pos = offset(import_rva)
    while True:
        desc = struct.unpack_from("<IIIII", data, pos)
        if not any(desc):
            break
        start = offset(desc[3])
        end = data.index(b"\0", start)
        result.append(data[start:end].decode("ascii").lower())
        pos += 20
    return result


def contains(data, text):
    return text.encode() in data or text.encode("utf-16le") in data


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check-metadata", action="store_true")
    ap.add_argument("--build", default="build")
    ap.add_argument("--ucrt64", default="C:/msys64/ucrt64")
    ap.add_argument("--hamlib", default="C:/hamlib")
    ap.add_argument("--output", default="release-dist")
    args = ap.parse_args()
    app, version, name = metadata()
    readme = jtverse_readme(version)
    if args.check_metadata:
        gh = os.environ.get("GITHUB_ENV")
        if gh:
            with open(gh, "a", encoding="utf-8", newline="\n") as f:
                f.write(f"JTVERSE_VERSION={version}\nJTVERSE_PACKAGE={name}\n")
        print(name)
        return

    build = Path(args.build)
    cache = read(build / "CMakeCache.txt")
    for required in ("CMAKE_BUILD_TYPE:STRING=Release", "OMNIJT_RX_ONLY:BOOL=OFF",
                     f"OMNIJT_VERSION:STRING={version}", f"OMNIJT_APP_NAME:STRING={app}"):
        if required not in cache.splitlines():
            raise SystemExit(f"Unexpected CMake configuration; expected {required}")

    roots = {
        "source": ROOT,
        "build": build,
        "ucrt64": Path(args.ucrt64),
        "hamlib": Path(args.hamlib),
    }
    manifest = json.loads(read(HERE / "windows-files.json"))
    stage = ROOT / "stage"
    if stage.exists():
        shutil.rmtree(stage)
    dest = stage / name
    dest.mkdir(parents=True)
    for rel, origin in sorted(manifest.items()):
        target = dest / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        if origin == "readme":
            target.write_bytes(readme.encode("utf-8"))
        elif origin == "qt.conf":
            target.write_bytes(b"[Paths]\r\nPlugins = ../plugins\r\n")
        else:
            kind, sub = origin.split(":", 1)
            source = roots[kind] / sub
            if not source.is_file():
                raise SystemExit(f"Missing package input for {rel}: {source}")
            shutil.copyfile(source, target)

    exe = (dest / "bin" / "JTverse.exe").read_bytes()
    for marker in (version, "TX test build", "MULTI-TX", "multitx_log.csv"):
        if not contains(exe, marker):
            raise SystemExit(f"JTverse.exe is missing expected TX-capable marker: {marker}")

    # Every imported DLL must be bundled, a Windows system DLL, or a known
    # optional dependency of the unused Qt SQL driver plugins.
    allowed = set(json.loads(read(HERE / "windows-system-dlls.json")))
    bundled = {p.name.lower() for p in dest.rglob("*") if p.is_file()}
    missing = {}
    for p in sorted(dest.rglob("*")):
        if p.suffix.lower() in (".exe", ".dll"):
            for dep in pe_imports(p):
                if dep in bundled or dep in allowed or dep.startswith(("api-ms-win-", "ext-ms-win-")):
                    continue
                missing.setdefault(dep, []).append(p.relative_to(dest).as_posix())
    if missing:
        raise SystemExit(f"Unpackaged DLL dependencies: {missing}")

    out = Path(args.output)
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    archive = out / f"{name}.zip"
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for p in sorted(dest.rglob("*")):
            if p.is_file():
                if p.suffix.lower() == ".zip":
                    raise SystemExit(f"Nested zip: {p}")
                info = zipfile.ZipInfo(p.relative_to(stage).as_posix(), (2020, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = 0o100644 << 16
                z.writestr(info, p.read_bytes(), compresslevel=6)
    with zipfile.ZipFile(archive) as z:
        if z.testzip() is not None:
            raise SystemExit("Zip integrity check failed")
        expected = sorted(f"{name}/{rel}" for rel in manifest)
        if sorted(z.namelist()) != expected:
            raise SystemExit("Zip contents do not match the manifest")

    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    (out / "SHA256SUMS").write_bytes(f"{digest}  {archive.name}\n".encode("ascii"))
    commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    print(f"{archive}: {len(manifest)} files, {archive.stat().st_size} bytes, SHA-256 {digest}, commit {commit}")
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8", newline="\n") as f:
            f.write(f"### {name}\n\n- Commit: {commit}\n- Files: {len(manifest)}\n"
                    f"- SHA-256: {digest}\n- Build: Release, OMNIJT_RX_ONLY=OFF\n")


if __name__ == "__main__":
    main()
