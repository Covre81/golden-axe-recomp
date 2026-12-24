#!/usr/bin/env python3
"""T-M5-1: guarda de que o GameSpec do Golden Axe nasce com video desligado.

Com video ligado por default o shift opcional de spawn passa a escrever em
g_ram por padrao, o que muda o estado do guest e a imagem de netplay. O teste
roda a MESMA guarda contra a arvore real e contra uma copia mutada em tmpdir:
a copia com .video_default != "off" PRECISA ser rejeitada pela guarda.
"""
import argparse, re, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SPEC = ROOT / "game" / "goldenaxe_spec.c"
PAT = re.compile(r'(\.video_default\s*=\s*)"([^"]+)"')


def guard(text: str) -> bool:
    """True somente se .video_default existe e vale exatamente "off"."""
    m = PAT.search(text)
    return m is not None and m.group(2) == "off"


def main() -> int:
    argparse.ArgumentParser().parse_known_args()
    if not SPEC.exists():
        sys.exit(f"nao achei {SPEC}")
    real = SPEC.read_text(encoding="utf-8", errors="replace")

    if not guard(real):
        print("FALHOU: .video_default nao e \"off\" na arvore real")
        return 1

    with tempfile.TemporaryDirectory() as d:
        mutated = Path(d) / "goldenaxe_spec.c"
        mutated.write_text(PAT.sub(r'\1"fit"', real, count=1), encoding="utf-8")
        mtext = mutated.read_text(encoding="utf-8")
        if mtext == real:
            print("FALHOU: a mutacao nao foi aplicada")
            return 1
        if guard(mtext):
            print("FALHOU: guarda aceitou a copia mutada (.video_default=fit)")
            return 1
    print("OK test_video_default_lock (guarda aceita real, rejeita mutacao fit)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())