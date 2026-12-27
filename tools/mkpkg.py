#!/usr/bin/env python3
"""
mkpkg — cria um pacote do PeachOS (.pkg).

    tools/mkpkg.py --name hello --version 1.0.0-1 \\
        --description "Mostra os argumentos recebidos" \\
        --file BIN/hello.elf=build/strip/hello.elf \\
        -o build/pkgs/hello-1.0.0-1.pkg

ou, com uma receita (package.info, no mesmo formato chave = valor do
.PKGINFO, mais as chaves de conteúdo `dir` e `tree`):

    tools/mkpkg.py --info programs/hello/package.info \\
        --file BIN/hello.elf=build/strip/hello.elf -o build/pkgs/hello.pkg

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


LIST_KEYS = ("depend", "conflict", "provide", "backup", "dir", "tree")
TEXT_KEYS = ("name", "version", "arch", "abi", "description", "license", "url", "essential")


def read_info(path: Path) -> dict[str, object]:
    """Lê uma receita package.info. `tree` é relativo à pasta da receita."""
    info: dict[str, object] = {k: [] for k in LIST_KEYS}
    for number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        key, sep, value = (part.strip() for part in line.partition("="))
        if not sep or not key:
            die(f"{path}:{number}: esperado 'chave = valor'")
        if key == "tree":
            value = str(path.parent / value)
        if key in LIST_KEYS:
            info[key].append(value)
        elif key in TEXT_KEYS:
            if key in info:
                die(f"{path}:{number}: chave '{key}' repetida")
            info[key] = value
        else:
            die(f"{path}:{number}: chave desconhecida '{key}'")
    return info


def apply_info(args: argparse.Namespace) -> None:
    """A receita preenche o que a linha de comando não disse; listas somam."""
    if not args.info:
        return
    info = read_info(args.info)
    for key in TEXT_KEYS:
        if key in info and getattr(args, key) in (None, "", False):
            value = info[key]
            if key == "abi":
                value = int(value)
            elif key == "essential":
                if value not in ("yes", "no"):
                    die(f"{args.info}: 'essential' deve ser yes ou no")
                value = value == "yes"
            setattr(args, key, value)
    for key in LIST_KEYS:
        setattr(args, key, info[key] + getattr(args, key))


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
    if args.essential:
        lines.append("essential = yes")
    for key, values in (("depend", args.depend), ("conflict", args.conflict),
                        ("provide", args.provide), ("backup", args.backup)):
        lines.extend(f"{key} = {v}" for v in values)
    return "\n".join(lines) + "\n"


def collect(file_specs: list[str], trees: list[str],
            extra_dirs: list[str]) -> tuple[dict[str, bytes], list[str]]:
    """Junta --file, --tree e --dir. Devolve (arquivos, diretórios)."""
    specs = list(file_specs)
    tree_dirs: list[str] = []
    for tree in trees:
        base = Path(tree)
        if not base.is_dir():
            die(f"--tree: '{tree}' não é um diretório")
        for path in sorted(base.rglob("*")):
            rel = path.relative_to(base).as_posix()
            if path.is_dir():
                tree_dirs.append(rel)
            elif path.is_file():
                specs.append(f"{rel}={path}")

    files: dict[str, bytes] = {}
    for spec in specs:
        if "=" not in spec:
            die(f"--file espera DESTINO=ORIGEM, veio '{spec}'")
        dest, src = spec.split("=", 1)
        if not safe_path(dest) or dest.endswith("/"):
            die(f"caminho de destino inválido: '{dest}'")
        if dest.lower() in (k.lower() for k in files):
            die(f"destino repetido (o FAT16 não diferencia maiúsculas): '{dest}'")
        files[dest] = Path(src).read_bytes()

    dirs: set[str] = set()
    for d in extra_dirs + tree_dirs:
        d = d.rstrip("/")
        if not safe_path(d):
            die(f"diretório inválido: '{d}'")
        dirs.add(d)
    for path in list(files) + list(dirs):
        parts = path.split("/")
        last = len(parts) if path in dirs else len(parts) - 1
        for i in range(1, last + 1):
            dirs.add("/".join(parts[:i]))
    if {d.lower() for d in dirs} & {f.lower() for f in files}:
        die("o mesmo caminho aparece como arquivo e como diretório")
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
    parser.add_argument("--info", type=Path, help="receita package.info")
    parser.add_argument("--name")
    parser.add_argument("--version", help="versão-revisão, ex.: 1.0.0-1")
    parser.add_argument("--arch")
    parser.add_argument("--abi", type=int)
    parser.add_argument("--description", default="")
    parser.add_argument("--license", default="")
    parser.add_argument("--url", default="")
    parser.add_argument("--essential", action="store_true",
                        help="o pkg recusa remover sem --force")
    parser.add_argument("--depend", action="append", default=[])
    parser.add_argument("--conflict", action="append", default=[])
    parser.add_argument("--provide", action="append", default=[])
    parser.add_argument("--backup", action="append", default=[])
    parser.add_argument("--file", action="append", default=[], metavar="DESTINO=ORIGEM")
    parser.add_argument("--tree", action="append", default=[], metavar="DIR",
                        help="inclui tudo de DIR, com caminhos relativos a ele")
    parser.add_argument("--dir", action="append", default=[], metavar="CAMINHO",
                        help="diretório do pacote, mesmo vazio")
    parser.add_argument("-o", "--output", required=True, type=Path)
    args = parser.parse_args()
    apply_info(args)
    args.arch = args.arch or "i686"
    args.abi = DEFAULT_ABI if args.abi is None else args.abi
    if not args.name or not args.version:
        die("--name e --version são obrigatórios (na linha de comando ou na receita)")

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

    files, dirs = collect(args.file, args.tree, args.dir)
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
