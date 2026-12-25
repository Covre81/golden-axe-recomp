#!/usr/bin/env python3
"""Os 4 callbacks de magia despachados por lea.l <addr>.l,a1 + bra.w $9dcc (jsr (a1)).

Todos os 4 chamadores de loc_9DCC ($009DF4: jsr (a1)) na ROM carregam o alvo
em A1 via lea.l absoluto antes do bra.w $9dcc:
  - $009C70 -> $009C96 (callback de magia, capturado em floor_coverage.toml no tyris_magic)
  - $009EB2 -> $009EEE (callback de magia, marcado como dc.b [Unknown data] no ga.asm)
  - $00A03E -> $00993A (callback rts, antes apenas label_00993A interior)
  - $00A078 -> $00A09C (callback com tail bra.w $b764, marcado como dc.b [Unknown data] no ga.asm)

Parte 1 (sem argumentos): verifica que game/game.toml lista os 4 em [functions].extra.
Parte 2 (--recompiler): verifica com mini-ROM sintético 68k (sem ROM da Sega) que
GenesisRecomp emite entradas de dispatch para callbacks em [functions].extra,
incluindo callback rts e callback com tail bra.w.

    python tests/test_magic_callbacks.py [--recompiler <GenesisRecomp.exe>]
"""
import argparse
import re
import subprocess
import tempfile
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAGIC_CALLBACKS = {0x00993A, 0x009C96, 0x009EEE, 0x00A09C}


def check_config() -> None:
    toml = tomllib.loads((ROOT / "game/game.toml").read_text(encoding="utf-8"))
    extra = {int(x) for x in toml["functions"]["extra"]}
    missing = MAGIC_CALLBACKS - extra
    assert not missing, f"callbacks de magia ausentes em game.toml [functions].extra: {[hex(m) for m in sorted(missing)]}"


CONFIG = """[game]
output_prefix = "mc"
[functions]
extra = [0x200, 0x220, 0x222]
[ram_layout]
game_mode = 0
vint_runcount = 0
vint_routine = 0
plc_pending = 0
initial_ssp = 0xFFFE00
vbla_stack = 0
intr_stack = 0
player_object = 0
level_modes = []
"""


def build_rom() -> bytes:
    rom = bytearray(b"\xff" * 0x400)
    rom[0:8] = bytes.fromhex("00fffe00 00000200")
    rom[0x100:0x200] = b" " * 256
    rom[0x100:0x104] = b"SEGA"
    # $200: lea.l $220.l,a1 (43F9 00000220) ; bra.w $210 (6000 0008)
    rom[0x200:0x20A] = bytes.fromhex("43f9 00000220 6000 0008")
    # $210: jsr (a1) (4E91) ; rts (4E75)
    rom[0x210:0x214] = bytes.fromhex("4e91 4e75")
    # $220: rts (4E75) — callback tipo 0x00993A
    rom[0x220:0x222] = bytes.fromhex("4e75")
    # $222: moveq #7,d6 (7C07) ; bra.w $230 (6000 000A) — callback tipo 0x00A09C
    rom[0x222:0x228] = bytes.fromhex("7c07 6000 000a")
    # $230: rts (4E75)
    rom[0x230:0x232] = bytes.fromhex("4e75")
    return bytes(rom)


def check_codegen(recompiler: Path) -> None:
    with tempfile.TemporaryDirectory(prefix="ga-magic-cb-") as temp:
        td = Path(temp)
        (td / "game.toml").write_text(CONFIG, encoding="utf-8")
        (td / "test.bin").write_bytes(build_rom())
        p = subprocess.run(
            [str(recompiler.resolve()), "test.bin", "--game", "game.toml", "--output-dir", "generated"],
            cwd=td, capture_output=True, text=True,
        )
        if p.returncode:
            raise RuntimeError(f"recompilador falhou ({p.returncode})\n{p.stdout}\n{p.stderr}")
        dispatch = (td / "generated" / "mc_dispatch.c").read_text(encoding="utf-8")
        for addr in (0x000220, 0x000222):
            pat = rf"\{{\s*0x{addr:06X}u,\s*func_{addr:06X}\s*\}}"
            hits = re.findall(pat, dispatch, flags=re.IGNORECASE)
            assert len(hits) == 1, f"esperado 1 entrada de dispatch para 0x{addr:06X}, achado {len(hits)}"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--recompiler", type=Path)
    args = ap.parse_args()
    check_config()
    print("PASS: game.toml lista os 4 callbacks de magia em [functions].extra")
    if args.recompiler:
        check_codegen(args.recompiler)
        print("PASS: recompilador emite entradas únicas de dispatch para callbacks rts e tail bra.w")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
