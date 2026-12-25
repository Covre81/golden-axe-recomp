#!/usr/bin/env python3
import argparse, os, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GAME, STUB, RUNNER = ROOT/"game", ROOT/"tests"/"c"/"stub", ROOT/"segagenesisrecomp"/"runner"
SRC = [GAME/"goldenaxe_video.c", GAME/"goldenaxe_options.c", GAME/"goldenaxe_hd_pack.c"]
UNIT = ROOT/"tests"/"c"/"test_hd_pack.c"

def find_vcvars():
    vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if vswhere.exists():
        r = subprocess.run(
            [str(vswhere), "-latest", "-products", "*", "-requires",
             "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
             "-property", "installationPath"],
            capture_output=True, text=True
        )
        if r.returncode == 0 and r.stdout.strip():
            cand = Path(r.stdout.strip()) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
            if cand.exists():
                return cand
    for env_var in ("ProgramFiles", "ProgramFiles(x86)"):
        base = os.environ.get(env_var)
        if not base:
            continue
        vs = Path(base) / "Microsoft Visual Studio"
        if vs.exists():
            for p in vs.rglob("VC/Auxiliary/Build/vcvars64.bat"):
                return p
    return None

def build_and_run():
    with tempfile.TemporaryDirectory(prefix="hd_pack_") as td:
        exe = Path(td)/"test_hd_pack.exe"
        args = ["cl", "/nologo", "/std:c11", "/utf-8", "/W3", f"/I{STUB}", f"/I{GAME}", f"/I{RUNNER}", f"/Fe{exe}", str(UNIT), *[str(s) for s in SRC]]
        if shutil.which("cl"):
            r = subprocess.run(args, cwd=td, capture_output=True, text=True)
        else:
            vcvars = find_vcvars()
            if not vcvars:
                raise SystemExit("vcvars64.bat nao encontrado")
            cmd = f'call "{vcvars}" >nul && ' + subprocess.list2cmdline(args)
            r = subprocess.run(cmd, shell=True, cwd=td, capture_output=True, text=True)
        if r.returncode: print(r.stdout, r.stderr); raise SystemExit(1)
        r = subprocess.run([str(exe)], cwd=td, capture_output=True, text=True)
        print(r.stdout, r.stderr)
        if r.returncode: raise SystemExit(1)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--recompiler", default=None); ap.parse_args()
    build_and_run()

if __name__ == "__main__": main()
