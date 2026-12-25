#!/usr/bin/env python3
"""T-M5-0: Determinismo de processo inteiro no GoldenAxeRecomp.exe real.

Prova que ativar recursos de apresentacao do M5 (internal_scale,
presentation_rate, GENESIS_SCREEN, widescreen com spawn_range=original,
hd_pack GAXP, e combinacoes all-ON) produz estado guest bit-a-bit identico
ao baseline (tudo OFF):
  - RUN_DONE state (cosim_state_hash: 68K CPU, timing/ciclos, RAM, Z80,
    Z80 RAM, handshake, VDP/VRAM/CRAM/VSRAM, YM2612, PSG, fila de audio)
  - --framelog linha-a-linha em TODOS os quadros (hash FNV-1a-64 dos 64 KB
    de RAM + PC e contadores em cada fronteira de quadro)
  - DUMP_RAM (64 KB) e DUMP_VRAM (64 KB) byte-a-byte identicos
  - GENESIS_RB_DIGEST_EVERY=1 ativo em todos os quadros
  - Prova negativa (RED): widescreen 16:9 + spawn_range=expanded DEVE
    divergir no gameplay real da Fase 1 (hook 0x0139EA), comprovando que o
    harness detecta vazamento de estado guest.

Contrato com tests/run_all.py ("Nao precisa de ROM"):
  Aceita --recompiler; se GoldenAxeRecomp.exe ou goldenaxe.bin nao existirem
  (ex.: CI sem ROM) e --require-exe nao for passado, imprime SKIP e sai 0.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_REL = ROOT / "build-release" / "Release"
DEFAULT_EXE = DEFAULT_REL / ("GoldenAxeRecomp.exe" if sys.platform == "win32" else "GoldenAxeRecomp")
DEFAULT_ROM = DEFAULT_REL / "goldenaxe.bin"

BENCH_FRAMES = 3200
PACED_FRAMES = 180


@dataclass
class CaseSpec:
    name: str
    mode: str  # "bench" or "paced"
    frames: int
    internal_scale: int = 1
    presentation_rate: int = 0
    screen: str = "raw"
    widescreen: str | None = None  # None, "16:9", "21:9"
    spawn_range: str = "original"
    hd_pack: bool = False
    expect_diverge: bool = False


@dataclass
class Observables:
    name: str
    frames: int
    run_done_state: str
    framelog_sha256: str
    framelog_lines: list[str]
    ram_sha256: str
    vram_sha256: str
    vram_bytes: bytes
    bench_state: str | None
    bench_audio: str | None
    z80_cycles: int | None
    presents: int | None
    interpolated: int | None
    shot_sha256: str | None
    stderr: str


def build_gameplay_script(path: Path, ram_out: Path, vram_out: Path, paced: bool) -> None:
    ram_s = str(ram_out).replace("\\", "/")
    vram_s = str(vram_out).replace("\\", "/")
    if paced:
        # Paced 180 frames (~3s): Sega logo -> title transition, exercises interpolation
        text = (
            "WAIT 150\n"
            "PRESS START 5\n"
            "WAIT 20\n"
            f"DUMP_RAM {ram_s}\n"
            f"DUMP_VRAM {vram_s}\n"
        )
    else:
        # Benchmark 2900 frames (~1.5s): Sega logo -> Title -> Arcade -> Char select -> Stage 1 -> walk right into enemies
        text = (
            "WAIT 400\n"
            "PRESS START 5\n"
            "WAIT 120\n"
            "PRESS START 5\n"
            "WAIT 120\n"
            "PRESS START 5\n"
            "WAIT 1650\n"
            "WAIT_RAM16 0xFFD042 0x0000\n"
            "HOLD RIGHT\n"
            "WAIT 320\n"
            "RELEASE RIGHT\n"
            "WAIT 40\n"
            f"DUMP_RAM {ram_s}\n"
            f"DUMP_VRAM {vram_s}\n"
        )
    path.write_text(text, encoding="utf-8", newline="\n")


def build_synthetic_gaxp(vram: bytes, out_path: Path, max_tiles: int = 256) -> int:
    """Constroi um pack GAXP valido a partir de tiles reais presentes na VRAM."""
    entries: list[bytes] = []
    total_tiles = min(len(vram) // 32, 2048)
    for tile_id in range(1, total_tiles):
        raw = vram[tile_id * 32 : (tile_id + 1) * 32]
        if any(raw):
            crc = zlib.crc32(raw) & 0xFFFFFFFF
            # Inverte nibbles (pixels visivelmente diferentes sem alterar estado guest)
            mod = bytes((b ^ 0xFF) for b in raw)
            # Entry 40 bytes: u16 tile, u32 crc32, u16 reserved, 32 bytes tile data
            entries.append(struct.pack("<HIH", tile_id, crc, 0) + mod)
            if len(entries) >= max_tiles:
                break
    if not entries:
        raise RuntimeError("Nenhum tile nao-nulo encontrado na VRAM para gerar pack GAXP")
    hdr = struct.pack("<IHHI", 0x50584147, 1, len(entries), 0)
    out_path.write_bytes(hdr + b"".join(entries))
    return len(entries)


def run_case(work_bin: Path, rom_copy: Path, work_root: Path, spec: CaseSpec, gaxp_path: Path | None) -> Observables:
    udir = work_root / f"case_{spec.name}"
    if udir.exists():
        shutil.rmtree(udir)
    udir.mkdir(parents=True)

    ws_en = 1 if spec.widescreen else 0
    ws_aspect = spec.widescreen if spec.widescreen else "16:9"
    (udir / "settings.ini").write_text(
        "[video]\n"
        f"internal_scale = {spec.internal_scale}\n"
        f"presentation_rate = {spec.presentation_rate}\n\n"
        "[launcher]\n"
        "skip_launcher = 1\n\n"
        "[mods.widescreen]\n"
        f"enabled = {ws_en}\n"
        f"aspect = {ws_aspect}\n",
        encoding="utf-8",
        newline="\n",
    )

    hd_lines = [f"spawn_range={spec.spawn_range}"]
    if spec.hd_pack:
        if not gaxp_path or not gaxp_path.exists():
            raise RuntimeError(f"Caso {spec.name} requer pack GAXP valido")
        hd_lines.append("hd_pack_on=1")
        hd_lines.append(f"hd_pack={gaxp_path}")
    else:
        hd_lines.append("hd_pack_on=0")
    (udir / "goldenaxe-video.ini").write_text("\n".join(hd_lines) + "\n", encoding="utf-8", newline="\n")

    ram_out = udir / "final.ram"
    vram_out = udir / "final.vram"
    flog_out = udir / "frames.log"
    shot_out = udir / "exit.png"
    script_out = udir / "run.input"
    build_gameplay_script(script_out, ram_out, vram_out, paced=(spec.mode == "paced"))

    env = os.environ.copy()
    env.update({
        "SDL_AUDIODRIVER": "dummy",
        "GENESIS_USER_DIR": str(udir),
        "GENESIS_NO_LAUNCHER": "1",
        "GENESIS_RUN_DONE": "1",
        "GENESIS_RB_DIGEST_EVERY": "1",
        "GENESIS_SCREEN": spec.screen,
        "GENESIS_SCREENSHOT_AT_EXIT": str(shot_out),
    })
    if spec.internal_scale > 1:
        env["GENESIS_INTERNAL_SCALE"] = str(spec.internal_scale)
    else:
        env.pop("GENESIS_INTERNAL_SCALE", None)

    exe = work_bin / ("GoldenAxeRecomp.exe" if sys.platform == "win32" else "GoldenAxeRecomp")
    cmd = [str(exe), str(rom_copy)]
    if spec.mode == "paced":
        env["LNG_SCRIPT"] = "1"
        env["LNG_TEST_HIDDEN"] = "1"
        cmd += ["--max-frames", str(spec.frames)]
    else:
        env.pop("LNG_SCRIPT", None)
        env.pop("LNG_TEST_HIDDEN", None)
        cmd += ["--benchmark", str(spec.frames)]

    cmd += ["--framelog", str(flog_out), "--input-script", str(script_out)]
    if spec.widescreen:
        cmd += ["--widescreen", spec.widescreen]

    r = subprocess.run(cmd, cwd=str(work_bin), env=env, capture_output=True, text=True, timeout=90)
    if r.returncode != 0:
        raise RuntimeError(f"[{spec.name}] exit={r.returncode}\nSTDERR:\n{r.stderr[-1000:]}")

    m_rd = re.search(r"RUN_DONE frames=(\d+) state=([0-9a-fA-F]{16})", r.stderr)
    if not m_rd:
        raise RuntimeError(f"[{spec.name}] RUN_DONE ausente no stderr:\n{r.stderr[-800:]}")
    rd_frames = int(m_rd.group(1))
    rd_state = m_rd.group(2).lower()
    if rd_frames != spec.frames:
        raise RuntimeError(f"[{spec.name}] frames={rd_frames} != esperado {spec.frames}")

    if not flog_out.exists():
        raise RuntimeError(f"[{spec.name}] framelog nao foi criado")
    flines = flog_out.read_text(encoding="utf-8").splitlines()
    if len(flines) != spec.frames:
        raise RuntimeError(f"[{spec.name}] framelog tem {len(flines)} linhas != {spec.frames}")
    flog_sha = hashlib.sha256(flog_out.read_bytes()).hexdigest()

    if not ram_out.exists() or ram_out.stat().st_size != 65536:
        raise RuntimeError(f"[{spec.name}] DUMP_RAM ausente ou tamanho != 65536")
    if not vram_out.exists() or vram_out.stat().st_size != 65536:
        raise RuntimeError(f"[{spec.name}] DUMP_VRAM ausente ou tamanho != 65536")
    ram_sha = hashlib.sha256(ram_out.read_bytes()).hexdigest()
    vram_bytes = vram_out.read_bytes()
    vram_sha = hashlib.sha256(vram_bytes).hexdigest()

    bench_state = bench_audio = None
    m_bench = re.search(r"GENESISRECOMP_BENCHMARK\s+(\{.*\})", r.stdout)
    if m_bench:
        bj = json.loads(m_bench.group(1))
        bench_state = bj.get("state_fnv1a64", "").lower()
        bench_audio = bj.get("audio_state_fnv1a64", "").lower()

    z80_cycles = None
    m_z80 = re.search(r"\[Z80-AOT\] cycles=(\d+)", r.stderr)
    if m_z80:
        z80_cycles = int(m_z80.group(1))

    presents = interpolated = None
    m_pres = re.search(r"\[presentation\] guest_ticks=(\d+) presents=(\d+) interpolated=(\d+)", r.stderr)
    if m_pres:
        presents = int(m_pres.group(2))
        interpolated = int(m_pres.group(3))

    shot_sha = hashlib.sha256(shot_out.read_bytes()).hexdigest() if shot_out.exists() else None

    # Verifica que as features realmente foram exercitadas (H1/H3)
    if spec.presentation_rate != 0:
        if interpolated is None or interpolated <= 0:
            raise RuntimeError(f"[{spec.name}] presentation_rate={spec.presentation_rate} nao interpolou (interpolated={interpolated})")
    if spec.screen != "raw":
        if f"present-time color model '{spec.screen}' ENABLED" not in r.stderr:
            raise RuntimeError(f"[{spec.name}] GENESIS_SCREEN={spec.screen} nao apareceu ativo no stderr")
    if spec.widescreen:
        if "widescreen" not in r.stderr.lower():
            raise RuntimeError(f"[{spec.name}] widescreen {spec.widescreen} nao apareceu ativo no stderr")

    return Observables(
        name=spec.name,
        frames=rd_frames,
        run_done_state=rd_state,
        framelog_sha256=flog_sha,
        framelog_lines=flines,
        ram_sha256=ram_sha,
        vram_sha256=vram_sha,
        vram_bytes=vram_bytes,
        bench_state=bench_state,
        bench_audio=bench_audio,
        z80_cycles=z80_cycles,
        presents=presents,
        interpolated=interpolated,
        shot_sha256=shot_sha,
        stderr=r.stderr,
    )


def compare_obs(obs: Observables, base: Observables) -> list[str]:
    mismatches: list[str] = []
    if obs.run_done_state != base.run_done_state:
        mismatches.append(f"RUN_DONE state {obs.run_done_state} != {base.run_done_state}")
    if obs.framelog_sha256 != base.framelog_sha256:
        first_diff = next((i for i, (a, b) in enumerate(zip(obs.framelog_lines, base.framelog_lines)) if a != b), -1)
        mismatches.append(f"framelog divergiu no quadro {first_diff}")
    if obs.ram_sha256 != base.ram_sha256:
        mismatches.append(f"RAM sha256 {obs.ram_sha256[:12]} != {base.ram_sha256[:12]}")
    if obs.vram_sha256 != base.vram_sha256:
        mismatches.append(f"VRAM sha256 {obs.vram_sha256[:12]} != {base.vram_sha256[:12]}")
    if base.bench_state and obs.bench_state and obs.bench_state != base.bench_state:
        mismatches.append(f"bench state {obs.bench_state} != {base.bench_state}")
    if base.bench_audio and obs.bench_audio and obs.bench_audio != base.bench_audio:
        mismatches.append(f"bench audio {obs.bench_audio} != {base.bench_audio}")
    if base.z80_cycles is not None and obs.z80_cycles is not None and obs.z80_cycles != base.z80_cycles:
        mismatches.append(f"Z80 cycles {obs.z80_cycles} != {base.z80_cycles}")
    return mismatches


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--recompiler", default=None, help="Aceito pelo contrato de tests/run_all.py")
    ap.add_argument("--exe", type=Path, default=DEFAULT_EXE)
    ap.add_argument("--rom", type=Path, default=DEFAULT_ROM)
    ap.add_argument("--require-exe", action="store_true", help="Falha se exe ou ROM nao existirem")
    ap.add_argument("--quick", action="store_true", help="Roda apenas baseline, presentation_120 e negativo")
    args = ap.parse_args()

    if not args.exe.exists() or not args.rom.exists():
        msg = f"SKIP test_m5_determinism: exe ({args.exe}) ou ROM ({args.rom}) ausente (contrato sem ROM)."
        if args.require_exe:
            print("FAIL:", msg, file=sys.stderr)
            return 1
        print(msg)
        return 0

    with tempfile.TemporaryDirectory(prefix="ga_m5_det_") as td:
        work_root = Path(td)
        work_bin = work_root / "bin"
        work_bin.mkdir()
        shutil.copy2(args.exe, work_bin / args.exe.name)
        rom_copy = work_bin / args.rom.name
        shutil.copy2(args.rom, rom_copy)
        sdl_dll = args.exe.parent / "SDL2.dll"
        if sdl_dll.exists():
            shutil.copy2(sdl_dll, work_bin / "SDL2.dll")

        # 1. Baselines (benchmark gameplay + paced)
        base_bench = run_case(work_bin, rom_copy, work_root, CaseSpec("baseline_bench", "bench", BENCH_FRAMES), None)
        print(f"BASE bench ({BENCH_FRAMES}f): state={base_bench.run_done_state} ram={base_bench.ram_sha256[:12]} vram={base_bench.vram_sha256[:12]} z80={base_bench.z80_cycles}")

        # Gera pack GAXP valido a partir dos tiles reais da VRAM do baseline
        gaxp_bench = work_root / "test_pack_bench.gaxp"
        n_tiles_b = build_synthetic_gaxp(base_bench.vram_bytes, gaxp_bench)
        print(f"GAXP bench pack: {n_tiles_b} tiles reais")

        base_paced = run_case(work_bin, rom_copy, work_root, CaseSpec("baseline_paced", "paced", PACED_FRAMES), None)
        print(f"BASE paced ({PACED_FRAMES}f): state={base_paced.run_done_state} ram={base_paced.ram_sha256[:12]} vram={base_paced.vram_sha256[:12]}")

        gaxp_paced = work_root / "test_pack_paced.gaxp"
        n_tiles_p = build_synthetic_gaxp(base_paced.vram_bytes, gaxp_paced)

        if args.quick:
            cases = [
                CaseSpec("presentation_120", "paced", PACED_FRAMES, presentation_rate=120),
                CaseSpec("negative_wide_expanded", "bench", BENCH_FRAMES, widescreen="16:9", spawn_range="expanded", expect_diverge=True),
            ]
        else:
            cases = [
                CaseSpec("internal_scale_2", "bench", BENCH_FRAMES, internal_scale=2),
                CaseSpec("screen_crt", "bench", BENCH_FRAMES, screen="crt"),
                CaseSpec("screen_composite", "bench", BENCH_FRAMES, screen="composite"),
                CaseSpec("widescreen_16x9", "bench", BENCH_FRAMES, widescreen="16:9"),
                CaseSpec("widescreen_21x9", "bench", BENCH_FRAMES, widescreen="21:9"),
                CaseSpec("hd_pack_4x3", "bench", BENCH_FRAMES, hd_pack=True),
                CaseSpec("hd_pack_wide_16x9", "bench", BENCH_FRAMES, widescreen="16:9", hd_pack=True),
                CaseSpec("presentation_120", "paced", PACED_FRAMES, presentation_rate=120),
                CaseSpec("all_on_4x3", "paced", PACED_FRAMES, internal_scale=2, presentation_rate=120, screen="crt", hd_pack=True),
                CaseSpec("all_on_wide", "paced", PACED_FRAMES, internal_scale=2, presentation_rate=120, screen="crt", widescreen="16:9", hd_pack=True),
                CaseSpec("negative_wide_expanded", "bench", BENCH_FRAMES, widescreen="16:9", spawn_range="expanded", expect_diverge=True),
            ]

        failures: list[str] = []
        obs_by_name: dict[str, Observables] = {}
        for spec in cases:
            base = base_paced if spec.mode == "paced" else base_bench
            gaxp = gaxp_paced if spec.mode == "paced" else gaxp_bench
            obs = run_case(work_bin, rom_copy, work_root, spec, gaxp if spec.hd_pack else None)
            obs_by_name[spec.name] = obs
            diffs = compare_obs(obs, base)

            if spec.expect_diverge:
                if not diffs:
                    failures.append(f"[{spec.name}] PROVA NEGATIVA FALHOU: era esperado divergir com spawn_range=expanded, mas bateu 100% com baseline")
                    print(f"FAIL {spec.name}: nao divergiu!")
                else:
                    print(f"PASS {spec.name} (RED proof): divergiu como esperado -> {'; '.join(diffs)}")
                continue

            # Para hd_pack_4x3, confirma tambem que o framebuffer de saida realmente mudou (H3)
            if spec.name == "hd_pack_4x3":
                if not obs.shot_sha256 or not base.shot_sha256 or obs.shot_sha256 == base.shot_sha256:
                    diffs.append("H3: screenshot de saida nao mudou com hd_pack_on=1")

            # Para hd_pack_wide_16x9, confirma tambem que o framebuffer 16:9 mudou vs widescreen_16x9 OFF
            if spec.name == "hd_pack_wide_16x9":
                wide_off = obs_by_name.get("widescreen_16x9")
                if not wide_off or not obs.shot_sha256 or not wide_off.shot_sha256 or obs.shot_sha256 == wide_off.shot_sha256:
                    diffs.append("H3-wide: screenshot de saida nao mudou com hd_pack_on=1 em 16:9")

            if diffs:
                failures.append(f"[{spec.name}] VAZAMENTO DETECTADO: {'; '.join(diffs)}")
                print(f"FAIL {spec.name}: {'; '.join(diffs)}")
            else:
                extra = ""
                if obs.interpolated is not None:
                    extra += f" interpolated={obs.interpolated}/{obs.presents}"
                if spec.name == "hd_pack_4x3":
                    extra += f" shot_diff=True ({obs.shot_sha256[:8]}!={base.shot_sha256[:8]})"
                elif spec.name == "hd_pack_wide_16x9":
                    wide_off = obs_by_name["widescreen_16x9"]
                    extra += f" shot_diff=True ({obs.shot_sha256[:8]}!={wide_off.shot_sha256[:8]})"
                print(f"PASS {spec.name} ({spec.mode} {spec.frames}f): state={obs.run_done_state} 100% identico{extra}")

        if failures:
            print("\nFALHAS T-M5-0:", file=sys.stderr)
            for f in failures:
                print(" -", f, file=sys.stderr)
            return 1

        print(f"\nT-M5-0 OK: {len(cases)} casos verificados (0 vazamentos + prova negativa RED confirmada).")
        return 0


if __name__ == "__main__":
    sys.exit(main())
