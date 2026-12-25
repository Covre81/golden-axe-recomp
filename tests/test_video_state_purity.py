#!/usr/bin/env python3
"""T-M5-0.1 / T-M5-2 / T-M5-3: pureza de estado do guest no renderer.

Compila goldenaxe_video.c e goldenaxe_options.c reais contra stubs minimos
e roda casos que exigem que o renderer NAO escreva em g_ram fora do shift
opcional, e que o default shipped seja nao mutante. Nao precisa de ROM.

    python tests/test_video_state_purity.py
    python tests/test_video_state_purity.py --expect-red
"""
import argparse, os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GAME = ROOT / "game"
STUB = ROOT / "tests" / "c" / "stub"
RUNNER = ROOT / "segagenesisrecomp" / "runner"
SRC = [GAME / "goldenaxe_video.c", GAME / "goldenaxe_options.c", GAME / "goldenaxe_hd_pack.c"]
UNIT = ROOT / "tests" / "c" / "test_video_state.c"

DRIFT = {
    "include/genesis_runtime.h": ["g_ram", "g_rom", "g_cpu", "A[8]"],
    "video/genesis_vdp.h": ["GVDP", "reg", "vram", "vsram", "cram"],
    "video/genesis_dac.h": ["genesis_dac_cram_to_argb", "GENESIS_DAC_NORMAL"],
    "cmd_server.h": ["cmd_send_response"],
}


def check_drift():
    missing = []
    for rel, names in DRIFT.items():
        path = RUNNER / rel
        if not path.exists():
            missing.append(f"{rel} (arquivo nao encontrado)")
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for n in names:
            if n not in text:
                missing.append(f"{rel}:{n}")
    if missing:
        sys.exit("stub desatualizado, symbols ausentes no cabecalho real: " + ", ".join(missing))


def spec_video_default():
    text = (GAME / "goldenaxe_spec.c").read_text(encoding="utf-8", errors="replace")
    m = re.search(r'\.video_default\s*=\s*"([^"]+)"', text)
    if not m:
        sys.exit("goldenaxe_spec.c sem .video_default")
    return m.group(1)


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


def build(tmp: Path) -> Path:
    exe = tmp / ("test_video_state.exe" if os.name == "nt" else "test_video_state")
    includes = [STUB, GAME, RUNNER]
    if os.name == "nt":
        cl = shutil.which("cl")
        vcvars = None if cl else find_vcvars()
        if not cl and not vcvars:
            sys.exit("nenhum compilador C (cl) encontrado")
        args = ["cl", "/nologo", "/std:c11", "/utf-8", "/W3"]
        for inc in includes:
            args += ["/I", str(inc)]
        args += [str(UNIT), *map(str, SRC), "/Fe:" + str(exe), "/Fo:" + str(tmp) + "\\"]
        if vcvars:
            cmdline = 'call "' + str(vcvars) + '" >nul && ' + subprocess.list2cmdline(args)
            r = subprocess.run(cmdline, capture_output=True, text=True, cwd=str(tmp), shell=True)
        else:
            r = subprocess.run(args, capture_output=True, text=True, cwd=str(tmp))
    else:
        cc = next((shutil.which(n) for n in ("cc", "gcc", "clang") if shutil.which(n)), None)
        if not cc:
            sys.exit("nenhum compilador C no PATH (cc/gcc/clang)")
        args = [cc, "-std=c11", "-O0", "-g", "-Wall", "-Wextra", "-Wno-unused-parameter"]
        for inc in includes:
            args += ["-I", str(inc)]
        args += [str(UNIT), *map(str, SRC), "-o", str(exe)]
        r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode:
        print(r.stdout)
        print(r.stderr)
        sys.exit("compilacao do teste falhou")
    return exe


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--recompiler")
    ap.add_argument("--expect-red", action="store_true",
                    help="exige que o default shipped ainda mute g_ram (prova RED)")
    args = ap.parse_args()
    check_drift()
    default = spec_video_default()
    with tempfile.TemporaryDirectory() as d:
        exe = build(Path(d))
        ini = Path(d) / "ini"
        ini.mkdir()
        (ini / "goldenaxe-video.ini").write_text("boss_ai_watchdog=0\n", encoding="utf-8")
        cmd = [str(exe), str(ini), default]
        if args.expect_red:
            cmd.append("red")
        r = subprocess.run(cmd, capture_output=True, text=True)
        print(r.stdout, end="")
        print(r.stderr, end="")
        return r.returncode


if __name__ == "__main__":
    raise SystemExit(main())