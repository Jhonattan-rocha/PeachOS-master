#!/usr/bin/env python3
"""
mkrepo — monta um repositório de pacotes do PeachOS (decisão D11).

    tools/mkrepo.py --name base --output build/repo build/pkgs/*.pkg

O resultado é um diretório que o pkg sabe usar como origem:

    build/repo/
      INDEX                 o índice (formato em programs/pkg/lib/repo.h)
      frase-1.0.0-1.pkg     os pacotes, com nome-versão
      ...

Cada bloco do INDEX é o .PKGINFO do pacote, exatamente como está dentro
dele, mais repo_file, repo_size e repo_checksum. A saída é reproduzível
(ordem alfabética, sem datas).
"""

from __future__ import annotations

import argparse
import hashlib
import re
import shutil
import sys
import tarfile
from pathlib import Path

INDEX_FORMAT = 1
NAME_RE = re.compile(r"^[a-z0-9][a-z0-9+._-]{0,63}$")


def die(msg: str) -> None:
    print(f"mkrepo: erro: {msg}", file=sys.stderr)
    sys.exit(1)


def read_pkginfo(package: Path) -> tuple[str, dict[str, str]]:
    """O texto do .PKGINFO (1º membro) e as chaves de valor único."""
    with tarfile.open(package, "r:") as tar:
        member = tar.next()
        if member is None or member.name != ".PKGINFO":
            die(f"{package}: o primeiro membro não é .PKGINFO")
        text = tar.extractfile(member).read().decode("utf-8")
    fields: dict[str, str] = {}
    for line in text.splitlines():
        key, sep, value = (part.strip() for part in line.partition("="))
        if sep and not line.lstrip().startswith("#"):
            if key.startswith("repo_"):
                die(f"{package}: .PKGINFO usa a chave reservada '{key}'")
            fields.setdefault(key, value)
    for key in ("name", "version"):
        if key not in fields:
            die(f"{package}: .PKGINFO sem '{key}'")
    return text, fields


def block(text: str, filename: str, data: bytes) -> str:
    # Sem linhas em branco nem comentários: a linha em branco separa blocos.
    lines = [line.rstrip() for line in text.splitlines()
             if line.strip() and not line.lstrip().startswith("#")]
    lines += [
        f"repo_file = {filename}",
        f"repo_size = {len(data)}",
        f"repo_checksum = sha256:{hashlib.sha256(data).hexdigest()}",
    ]
    return "\n".join(lines) + "\n"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--name", required=True, help="nome do repositório (ex.: base)")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("packages", nargs="+", type=Path)
    args = parser.parse_args()

    if not NAME_RE.match(args.name):
        die(f"nome de repositório inválido: '{args.name}'")

    entries: dict[str, tuple[str, str, bytes]] = {}
    for package in args.packages:
        text, fields = read_pkginfo(package)
        name = fields["name"]
        if name in entries:
            die(f"o pacote '{name}' aparece duas vezes")
        filename = f"{name}-{fields['version']}.pkg"
        entries[name] = (text, filename, package.read_bytes())

    # Recria a saída, mas só apaga o que parece um repositório nosso.
    out = args.output
    if out.exists():
        if any(out.iterdir()) and not (out / "INDEX").is_file():
            die(f"{out} não está vazio e não tem INDEX; não vou apagar")
        shutil.rmtree(out)
    out.mkdir(parents=True)

    blocks = [f"# Indice do repositorio {args.name} (gerado por tools/mkrepo.py)\n"
              f"index = {INDEX_FORMAT}\nrepo = {args.name}\n"]
    for name in sorted(entries):
        text, filename, data = entries[name]
        (out / filename).write_bytes(data)
        blocks.append(block(text, filename, data))
    (out / "INDEX").write_text("\n".join(blocks), encoding="utf-8")
    print(f"  {out}: repositorio '{args.name}', {len(entries)} pacotes")


if __name__ == "__main__":
    main()
