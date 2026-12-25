#!/usr/bin/env python3
import argparse, os, subprocess, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
COMMON = ROOT / "segagenesisrecomp" / "external" / "m68k-recomp-core" / "common"
ROM_INC = ROOT / "segagenesisrecomp" / "recompiler" / "src"
UNIT = ROOT / "tests" / "c" / "test_mul_imm_timing.c"
SRC = COMMON / "m68k_timing.c"


def find_vcvars():
    pf = os.environ.get("ProgramFiles(x86)")
    if pf:
        r = Path(pf) / "Microsoft Visual Studio"
        if r.exists():
            for p in r.rglob("VC/Auxiliary/Build/vcvars64.bat"):
                return str(p)
    raise SystemExit("vcvars64.bat nao encontrado")


def build_and_run():
    with tempfile.TemporaryDirectory(prefix="mul_imm_timing_") as td:
        exe = Path(td) / "test_mul_imm_timing.exe"
        cmd = (
            f'call "{find_vcvars()}" >nul && '
            f'cl /nologo /std:c11 /utf-8 /W3 /I"{COMMON}" /I"{ROM_INC}" /Fe"{exe}" "{UNIT}" "{SRC}"'
        )
        r = subprocess.run(cmd, shell=True, cwd=td, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout, r.stderr)
            raise SystemExit(1)
        r = subprocess.run([str(exe)], cwd=td, capture_output=True, text=True)
        print(r.stdout.strip(), r.stderr.strip())
        if r.returncode:
            raise SystemExit(1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--recompiler", default=None)
    ap.parse_args()
    build_and_run()


if __name__ == "__main__":
    main()
