#!/usr/bin/env python3
import argparse, os, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GAME, STUB, RUNNER = ROOT/"game", ROOT/"tests"/"c"/"stub", ROOT/"segagenesisrecomp"/"runner"
SRC = [GAME/"goldenaxe_video.c", GAME/"goldenaxe_options.c", GAME/"goldenaxe_hd_pack.c"]
UNIT = ROOT/"tests"/"c"/"test_hd_pack.c"

def find_vcvars():
    roots = [Path(os.environ["ProgramFiles(x86)"])/"Microsoft Visual Studio" if "ProgramFiles(x86)" in os.environ else None]
    for r in roots:
        if r and r.exists():
            for p in r.rglob("VC/Auxiliary/Build/vcvars64.bat"):
                return str(p)
    raise SystemExit("vcvars64.bat nao encontrado")

def build_and_run():
    with tempfile.TemporaryDirectory(prefix="hd_pack_") as td:
        exe = Path(td)/"test_hd_pack.exe"
        cmd = f'call "{find_vcvars()}" >nul && cl /nologo /std:c11 /utf-8 /W3 /I"{STUB}" /I"{GAME}" /I"{RUNNER}" /Fe"{exe}" "{UNIT}" ' + " ".join(f'"{s}"' for s in SRC)
        r = subprocess.run(cmd, shell=True, cwd=td, capture_output=True, text=True)
        if r.returncode: print(r.stdout, r.stderr); raise SystemExit(1)
        r = subprocess.run([str(exe)], cwd=td, capture_output=True, text=True)
        print(r.stdout, r.stderr)
        if r.returncode: raise SystemExit(1)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--recompiler", default=None); ap.parse_args()
    build_and_run()

if __name__ == "__main__": main()
