#!/usr/bin/env python3
"""
Gera os pacotes de tests/unit/test_pkg_install.c, todos pelo mkpkg.py de
verdade.

    python3 pkg_install_fixtures.py DIRETÓRIO

Cada pacote existe para exercitar uma regra da instalação ou da remoção:

    base       essencial; dona de BIN/, ETC/ e SHARE/; ETC/base.conf é `backup`
    hello      depende de base; BIN/hello.elf e um diretório próprio
    libfoo     `provide = foo=2.0`
    app        `depend = foo>=2.0` (satisfeita por libfoo, pelo provide)
    conflito   `conflict = hello` (testado nos dois sentidos: instalando
               conflito com hello presente, e hello com conflito presente)
    intruso    traz BIN/hello.elf, que é de hello
    solto      traz BIN/solto.elf, que o teste cria antes sem dono
    futuro     abi = 99
    x64        arch = x86_64
    corrompido o conteúdo não bate com o SHA-256 do .FILES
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


def make(name: str, *args: str, version: str = "1.0-1") -> None:
    subprocess.run([sys.executable, str(mkpkg), "--name", name, "--version", version,
                    *args, "-o", str(out / f"{name}.pkg")], check=True)


hello_elf = content("hello.elf", bytes(range(256)) * 40)
leia_me = content("leia-me.txt", "Leia-me do hello\n".encode())
base_conf = content("base.conf", b"cor = azul\n")
docs = content("docs.txt", b"documentacao\n")

make("base", "--essential", "--backup", "ETC/base.conf",
     "--dir", "BIN", "--dir", "SHARE",
     "--file", f"ETC/base.conf={base_conf}",
     "--file", f"SHARE/base/docs.txt={docs}")
make("hello", "--depend", "base",
     "--file", f"BIN/hello.elf={hello_elf}",
     "--file", f"SHARE/hello/Leia me.txt={leia_me}")
make("libfoo", "--provide", "foo=2.0",
     "--file", f"LIB/libfoo.txt={content('libfoo.txt', b'foo 2.0')}", version="2.0-1")
make("app", "--depend", "foo>=2.0",
     "--file", f"BIN/app.elf={content('app.elf', b'app')}")
make("conflito", "--conflict", "hello",
     "--file", f"BIN/conflito.elf={content('conflito.elf', b'conflito')}")
make("intruso", "--file", f"BIN/hello.elf={content('intruso.elf', b'intruso')}")
make("solto", "--file", f"BIN/solto.elf={content('solto.elf', b'do pacote')}")
make("futuro", "--abi", "99", "--file", f"BIN/futuro.elf={content('futuro.elf', b'f')}")
make("x64", "--arch", "x86_64", "--file", f"BIN/x64.elf={content('x64.elf', b'x')}")

# Corrompido: troca bytes do conteúdo depois de empacotar. O cabeçalho tar
# continua válido (o checksum dele só cobre o cabeçalho); só o SHA-256 do
# .FILES denuncia.
make("corrompido", "--file", f"BIN/corrompido.elf={content('corrompido.elf', b'CONTEUDO-ORIGINAL')}")
pkg = out / "corrompido.pkg"
data = pkg.read_bytes()
assert data.count(b"CONTEUDO-ORIGINAL") == 1
pkg.write_bytes(data.replace(b"CONTEUDO-ORIGINAL", b"CONTEUDO-ALTERADO"))
