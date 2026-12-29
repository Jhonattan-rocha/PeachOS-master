#!/usr/bin/env python3
"""
Gera os repositórios de tests/unit/test_pkg_repo.c com o mkpkg.py e o
mkrepo.py de verdade.

    python3 pkg_repo_fixtures.py DIRETÓRIO

    repo/        "base": base, libfoo 2.0 (provide foo=2.0), app (foo>=2.0),
                 frase → frase-dados, conflita (conflict app), ciclo-a ⇄
                 ciclo-b, orfao (depende de algo que não existe),
                 precisa-novo (libfoo>=3.0), futuro (abi 99), briga
                 (depende de libfoo e conflita com foo)
    extra/       "extra": libfoo 3.0 (o base tem a 2.0: a ordem importa)
    novo/        "novo": libfoo 2.1, frase-dados 1.1, app 1.1 (que passa a
                 depender de novidade), novidade, pede-novo (libfoo>=2.1)
    corrompido/  "base" com o INDEX certo, mas frase-dados alterado
    quebrado/    "base" com um INDEX inválido
"""

import shutil
import subprocess
import sys
from pathlib import Path

out = Path(sys.argv[1])
tools = Path(__file__).resolve().parents[2] / "tools"
src = out / "src"
pkgs = out / "pkgs"
src.mkdir(parents=True, exist_ok=True)
pkgs.mkdir(exist_ok=True)


def content(name: str, data: bytes) -> Path:
    path = src / name
    path.write_bytes(data)
    return path


def make(name: str, *args: str, version: str = "1.0-1", out_name: str | None = None) -> Path:
    target = pkgs / f"{out_name or name}.pkg"
    subprocess.run([sys.executable, str(tools / "mkpkg.py"), "--name", name, "--version", version,
                    *args, "-o", str(target)], check=True)
    return target


def mkrepo(name: str, directory: Path, packages: list[Path]) -> None:
    subprocess.run([sys.executable, str(tools / "mkrepo.py"), "--name", name,
                    "--output", str(directory), *map(str, packages)], check=True, capture_output=True)


base_conf = content("base.conf", b"x = 1\n")
frases = content("frases.txt", b"Agua mole em pedra dura\n")

base_pkgs = [
    make("base", "--essential", "--dir", "BIN", "--dir", "SHARE",
         "--file", f"ETC/base.conf={base_conf}"),
    make("libfoo", "--provide", "foo=2.0",
         "--file", f"LIB/libfoo.txt={content('libfoo2.txt', b'foo 2.0')}", version="2.0-1"),
    make("app", "--depend", "foo>=2.0", "--depend", "base",
         "--file", f"BIN/app.elf={content('app.elf', b'app')}"),
    make("frase-dados", "--file", f"SHARE/frase/frases.txt={frases}"),
    make("frase", "--depend", "frase-dados", "--file", f"BIN/frase.elf={content('frase.elf', b'frase')}"),
    make("conflita", "--conflict", "app", "--file", f"BIN/conflita.elf={content('conflita.elf', b'c')}"),
    make("ciclo-a", "--depend", "ciclo-b", "--file", f"BIN/ciclo-a.elf={content('ca.elf', b'a')}"),
    make("ciclo-b", "--depend", "ciclo-a", "--file", f"BIN/ciclo-b.elf={content('cb.elf', b'b')}"),
    make("orfao", "--depend", "nao-existe>=1.0", "--file", f"BIN/orfao.elf={content('orfao.elf', b'o')}"),
    make("precisa-novo", "--depend", "libfoo>=3.0", "--file", f"BIN/novo.elf={content('novo.elf', b'n')}"),
    make("futuro", "--abi", "99", "--file", f"BIN/futuro.elf={content('futuro.elf', b'f')}"),
    # depende de libfoo e conflita com foo, que a libfoo fornece: o plano
    # [libfoo, briga] conflita consigo mesmo
    make("briga", "--depend", "libfoo", "--conflict", "foo",
         "--file", f"BIN/briga.elf={content('briga.elf', b'b')}"),
    # preso à libfoo 2.0: impede atualizar a libfoo para a 2.1 do "novo"
    make("preso", "--depend", "libfoo<2.1", "--file", f"BIN/preso.elf={content('preso.elf', b'p')}"),
]
mkrepo("base", out / "repo", base_pkgs)

# "novo": versões mais novas, para pkg upgrade (vem ANTES do base no REPOS).
frases_novas = content("frases-novas.txt", b"Agua mole em pedra dura\nDevagar se vai ao longe\n")
novo_pkgs = [
    make("libfoo", "--provide", "foo=2.1", "--file",
         f"LIB/libfoo.txt={content('libfoo21.txt', b'foo 2.1')}", version="2.1-1", out_name="libfoo21"),
    make("frase-dados", "--file", f"SHARE/frase/frases.txt={frases_novas}", version="1.1-1",
         out_name="frase-dados11"),
    # a versão nova do app precisa de um pacote que a antiga não precisava
    make("app", "--depend", "foo>=2.0", "--depend", "base", "--depend", "novidade",
         "--file", f"BIN/app.elf={content('app11.elf', b'app 1.1')}", version="1.1-1", out_name="app11"),
    make("novidade", "--file", f"BIN/novidade.elf={content('novidade.elf', b'n')}"),
    # só a libfoo 2.1 serve: instalar este ATUALIZA a libfoo
    make("pede-novo", "--depend", "libfoo>=2.1",
         "--file", f"BIN/pede-novo.elf={content('pede-novo.elf', b'p')}"),
]
mkrepo("novo", out / "novo", novo_pkgs)

libfoo3 = make("libfoo", "--provide", "foo=3.0", "--file",
               f"LIB/libfoo.txt={content('libfoo3.txt', b'foo 3.0')}", version="3.0-1", out_name="libfoo3")
mkrepo("extra", out / "extra", [libfoo3])

# Corrompido: o INDEX diz uma coisa, o arquivo tem outra (mesmo tamanho).
shutil.copytree(out / "repo", out / "corrompido")
victim = out / "corrompido" / "frase-dados-1.0-1.pkg"
data = victim.read_bytes()
assert data.count(b"Agua mole em pedra dura") == 1
victim.write_bytes(data.replace(b"Agua mole em pedra dura", b"Agua dura em pedra mole"))

# Quebrado: um INDEX que não passa na validação.
shutil.copytree(out / "repo", out / "quebrado")
index = out / "quebrado" / "INDEX"
index.write_text(index.read_text().replace("repo_checksum = sha256:", "repo_checksum = md5:", 1))
