#!/usr/bin/env python3
"""
Gera os pacotes de tests/unit/test_pkg_upgrade.c com o mkpkg.py de verdade.

    python3 pkg_upgrade_fixtures.py DIRETÓRIO

    cfg-1   BIN/cfg.elf "v1", ETC/cfg.conf "cor = azul" e ETC/outro.conf
            (as duas `backup`), SHARE/cfg/velho.txt
    cfg-2   cfg.elf "v2", cfg.conf IGUAL, SHARE/cfg2/novo.txt; sem
            velho.txt (e sem SHARE/cfg/) e sem outro.conf
    cfg-3   cfg.elf "v3", cfg.conf MUDOU ("cor = verde")
    cfg-4   depende de algo que não existe
    cfg-5   traz BIN/outro.elf, que é do pacote outro
    cfg-6   SHARE/cfg2/novo.txt vira diretório
    libfoo-2, libfoo-3 (provide foo=2.0 e foo=3.0); app depende de libfoo<3.0
    outro   BIN/outro.elf
"""

import subprocess
import sys
from pathlib import Path

out = Path(sys.argv[1])
src = out / "src"
src.mkdir(parents=True, exist_ok=True)
mkpkg = Path(__file__).resolve().parents[2] / "tools/mkpkg.py"


def content(name: str, data: bytes) -> Path:
    path = src / name
    path.write_bytes(data)
    return path


def make(out_name: str, name: str, version: str, *args: str) -> None:
    subprocess.run([sys.executable, str(mkpkg), "--name", name, "--version", version, *args,
                    "-o", str(out / f"{out_name}.pkg")], check=True)


azul = content("azul.conf", b"cor = azul\n")
verde = content("verde.conf", b"cor = verde\n")
outro_conf = content("outro.conf", b"x = 1\n")
novo = content("novo.txt", b"novo\n")
backups = ["--backup", "ETC/cfg.conf", "--backup", "ETC/outro.conf"]

make("cfg-1", "cfg", "1.0-1", *backups,
     "--file", f"BIN/cfg.elf={content('v1', b'v1')}",
     "--file", f"ETC/cfg.conf={azul}",
     "--file", f"ETC/outro.conf={outro_conf}",
     "--file", f"SHARE/cfg/velho.txt={content('velho.txt', b'velho')}")
make("cfg-2", "cfg", "2.0-1", *backups,
     "--file", f"BIN/cfg.elf={content('v2', b'v2')}",
     "--file", f"ETC/cfg.conf={azul}",
     "--file", f"SHARE/cfg2/novo.txt={novo}")
make("cfg-3", "cfg", "3.0-1", *backups,
     "--file", f"BIN/cfg.elf={content('v3', b'v3')}",
     "--file", f"ETC/cfg.conf={verde}",
     "--file", f"SHARE/cfg2/novo.txt={novo}")
make("cfg-4", "cfg", "4.0-1", "--depend", "nada>=1",
     "--file", f"BIN/cfg.elf={content('v4', b'v4')}")
make("cfg-5", "cfg", "5.0-1",
     "--file", f"BIN/cfg.elf={content('v5', b'v5')}",
     "--file", f"BIN/outro.elf={content('intruso', b'intruso')}")
make("cfg-6", "cfg", "6.0-1",
     "--file", f"BIN/cfg.elf={content('v6', b'v6')}",
     "--file", f"SHARE/cfg2/novo.txt/agora-e-diretorio.txt={novo}")

make("libfoo-2", "libfoo", "2.0-1", "--provide", "foo=2.0",
     "--file", f"LIB/libfoo.txt={content('foo2', b'foo 2')}")
make("libfoo-3", "libfoo", "3.0-1", "--provide", "foo=3.0",
     "--file", f"LIB/libfoo.txt={content('foo3', b'foo 3')}")
make("app", "app", "1.0-1", "--depend", "libfoo<3.0",
     "--file", f"BIN/app.elf={content('app', b'app')}")
make("outro", "outro", "1.0-1", "--file", f"BIN/outro.elf={content('outro', b'outro')}")
