#!/usr/bin/env python3
"""
mkpkg — cria um pacote do PeachOS (.pkg).

    tools/mkpkg.py --name hello --version 1.0.0-1 \\
        --description "Mostra os argumentos recebidos" \\
        --file BIN/hello.elf=build/strip/hello.elf \\
        -o build/pkgs/hello-1.0.0-1.pkg

Um pacote é um tar no formato ustar (docs/conceitos/08-pacotes.md):

    .PKGINFO   manifesto (sempre o 1º membro)
    .FILES     "tipo sha256 tamanho caminho" de cada item (sempre o 2º)
    BIN/...    o conteúdo, com caminhos relativos à raiz "0:/"

A saída é reproduzível: datas fixas (SOURCE_DATE_EPOCH ou 0), dono 0 e
ordem alfabética, então o mesmo conteúdo gera sempre o mesmo arquivo.
Quem LÊ pacotes é a libpkg, em C (programs/pkg/lib); os testes unitários
conferem que os dois lados concordam.
"""

from __future__ import annotations

import argparse
import hashlib
import io
import os
import re
import sys
import tarfile
from pathlib import Path

FORMAT = 1
DEFAULT_ABI = 1

NAME_RE = re.compile(r"^[a-z0-9][a-z0-9+._-]{0,63}$")
VERSION_RE = re.compile(r"^(\d+:)?[A-Za-z0-9._+~]+-\d+(\.\d+)?$")
DEP_RE = re.compile(
    r"^[a-z0-9][a-z0-9+._-]{0,63}((>=|<=|=|<|>)(\d+:)?[A-Za-z0-9._+~]+(-\d+(\.\d+)?)?)?$")


def die(msg: str) -> None:
    print(f"mkpkg: erro: {msg}", file=sys.stderr)
    sys.exit(1)


def safe_path(path: str) -> bool:
    """As mesmas regras de pkg_path_safe (programs/pkg/lib/common.c)."""
    if not path or path.startswith("/") or "\\" in path or ":" in path:
        return False
    parts = path.rstrip("/").split("/")
    return all(p not in ("", ".", "..") and not any(ord(c) < 0x20 for c in p) for p in parts)


def manifest_text(args: argparse.Namespace) -> str:
    lines = [
        f"format = {FORMAT}",
        f"name = {args.name}",
        f"version = {args.version}",
        f"arch = {args.arch}",
        f"abi = {args.abi}",
    ]
    for key in ("description", "license", "url"):
        value = getattr(args, key)
        if value:
            lines.append(f"{key} = {value}")
    for key, values in (("depend", args.depend), ("conflict", args.conflict),
                        ("provide", args.provide), ("backup", args.backup)):
        lines.extend(f"{key} = {v}" for v in values)
    return "\n".join(lines) + "\n"


def collect(file_specs: list[str]) -> tuple[dict[str, bytes], list[str]]:
    files: dict[str, bytes] = {}
    for spec in file_specs:
        if "=" not in spec:
            die(f"--file espera DESTINO=ORIGEM, veio '{spec}'")
        dest, src = spec.split("=", 1)
        if not safe_path(dest) or dest.endswith("/"):
            die(f"caminho de destino inválido: '{dest}'")
        if dest.lower() in (k.lower() for k in files):
            die(f"destino repetido (o FAT16 não diferencia maiúsculas): '{dest}'")
        files[dest] = Path(src).read_bytes()

    dirs: set[str] = set()
    for dest in files:
        parts = dest.split("/")[:-1]
        for i in range(1, len(parts) + 1):
            dirs.add("/".join(parts[:i]))
    return files, sorted(dirs)


def files_text(files: dict[str, bytes], dirs: list[str]) -> str:
    lines = [f"d - 0 {d}/" for d in dirs]
    for dest in sorted(files):
        data = files[dest]
        lines.append(f"f {hashlib.sha256(data).hexdigest()} {len(data)} {dest}")
    return "\n".join(lines) + "\n"


def tar_member(name: str, data: bytes | None, mtime: int) -> tuple[tarfile.TarInfo, io.BytesIO | None]:
    info = tarfile.TarInfo(name)
    info.mtime = mtime
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    if data is None:
        info.type = tarfile.DIRTYPE
        info.mode = 0o755
        return info, None
    info.mode = 0o644
    info.size = len(data)
    return info, io.BytesIO(data)


def write_package(output: Path, members: list[tuple[str, bytes | None]]) -> None:
    mtime = int(os.environ.get("SOURCE_DATE_EPOCH", "0"))
    # Sem o preenchimento padrão de 10 KiB no fim: dois blocos zerados bastam.
    tarfile.RECORDSIZE = tarfile.BLOCKSIZE
    tmp = output.with_suffix(output.suffix + ".tmp")
    with tarfile.open(tmp, "w", format=tarfile.USTAR_FORMAT, encoding="utf-8") as tar:
        for name, data in members:
            info, stream = tar_member(name, data, mtime)
            tar.addfile(info, stream)
    tmp.replace(output)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--name", required=True)
    parser.add_argument("--version", required=True, help="versão-revisão, ex.: 1.0.0-1")
    parser.add_argument("--arch", default="i686")
    parser.add_argument("--abi", type=int, default=DEFAULT_ABI)
    parser.add_argument("--description", default="")
    parser.add_argument("--license", default="")
    parser.add_argument("--url", default="")
    parser.add_argument("--depend", action="append", default=[])
    parser.add_argument("--conflict", action="append", default=[])
    parser.add_argument("--provide", action="append", default=[])
    parser.add_argument("--backup", action="append", default=[])
    parser.add_argument("--file", action="append", default=[], metavar="DESTINO=ORIGEM")
    parser.add_argument("-o", "--output", required=True, type=Path)
    args = parser.parse_args()

    if not NAME_RE.match(args.name):
        die(f"nome de pacote inválido: '{args.name}'")
    if not VERSION_RE.match(args.version):
        die(f"versão inválida: '{args.version}' (esperado versão-revisão, ex.: 1.0.0-1)")
    for dep in args.depend + args.conflict + args.provide:
        if not DEP_RE.match(dep):
            die(f"dependência inválida: '{dep}'")
    for path in args.backup:
        if not safe_path(path):
            die(f"caminho inválido em --backup: '{path}'")

    files, dirs = collect(args.file)
    members: list[tuple[str, bytes | None]] = [
        (".PKGINFO", manifest_text(args).encode()),
        (".FILES", files_text(files, dirs).encode()),
    ]
    members += [(d, None) for d in dirs]
    members += [(dest, files[dest]) for dest in sorted(files)]

    args.output.parent.mkdir(parents=True, exist_ok=True)
    write_package(args.output, members)


if __name__ == "__main__":
    main()
