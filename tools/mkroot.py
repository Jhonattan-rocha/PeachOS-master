#!/usr/bin/env python3
"""
mkroot — monta a raiz do disco do PeachOS INSTALANDO pacotes (decisão D9).

    tools/mkroot.py --pkg build/host/pkg --root build/root build/pkgs/*.pkg

Quem instala é o próprio `pkg`, compilado para o Linux e rodando com
--root, como o `pacman --root` e o `dpkg --root`. O resultado é exatamente o
que o PeachOS veria depois de instalar os mesmos pacotes: o banco em
VAR/LIB/PKG sabe a quem pertence cada arquivo desde o primeiro boot.

Passos:
  1. apaga e recria a raiz (só se ela parecer uma raiz do PeachOS ou estiver
     vazia: nunca apaga um diretório qualquer por engano);
  2. ordena os pacotes de modo que as dependências venham antes;
  3. `pkg --root RAIZ install` em cada um;
  4. copia cada pacote para VAR/CACHE/PKG/<nome>-<versão>.pkg, para o
     PeachOS poder reinstalar o que for removido;
  5. `pkg --root RAIZ check`: tudo o que foi instalado confere.
"""

from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

CACHE = Path("VAR/CACHE/PKG")
DB_MARKER = Path("VAR/LIB/PKG/FORMAT")


def die(msg: str) -> None:
    print(f"mkroot: erro: {msg}", file=sys.stderr)
    sys.exit(1)


def manifest(package: Path) -> dict[str, list[str]]:
    """Lê o .PKGINFO (o 1º membro do tar). Chaves repetíveis viram listas."""
    with tarfile.open(package, "r:") as tar:
        member = tar.next()
        if member is None or member.name != ".PKGINFO":
            die(f"{package}: o primeiro membro não é .PKGINFO")
        text = tar.extractfile(member).read().decode("utf-8")
    fields: dict[str, list[str]] = {}
    for line in text.splitlines():
        key, sep, value = (part.strip() for part in line.partition("="))
        if sep:
            fields.setdefault(key, []).append(value)
    return fields


def dep_name(dep: str) -> str:
    return re.split(r"[<>=]", dep, maxsplit=1)[0]


def install_order(packages: list[Path]) -> list[tuple[Path, dict[str, list[str]]]]:
    """Dependências primeiro (pelo nome ou por `provide`; versões o pkg confere)."""
    pending = [(p, manifest(p)) for p in packages]
    done: set[str] = set()
    ordered = []
    while pending:
        for i, (path, info) in enumerate(pending):
            if all(dep_name(d) in done for d in info.get("depend", [])):
                break
        else:
            i = 0   # dependência que nenhum pacote fornece: o pkg explica
        path, info = pending.pop(i)
        ordered.append((path, info))
        done.add(info["name"][0])
        done.update(dep_name(p) for p in info.get("provide", []))
    return ordered


def pkg(binary: Path, root: Path, *args: str) -> None:
    result = subprocess.run([str(binary), "--root", str(root), *args],
                            capture_output=True, text=True)
    if result.returncode != 0:
        die(f"pkg {' '.join(args)} falhou:\n{result.stdout}{result.stderr}")


def fresh_root(root: Path) -> None:
    if root.exists():
        if any(root.iterdir()) and not (root / DB_MARKER).is_file():
            die(f"{root} não está vazio e não parece uma raiz do PeachOS; não vou apagar")
        shutil.rmtree(root)
    root.mkdir(parents=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--pkg", required=True, type=Path, help="o pkg compilado para o host")
    parser.add_argument("--root", required=True, type=Path)
    parser.add_argument("packages", nargs="+", type=Path)
    args = parser.parse_args()

    fresh_root(args.root)
    for path, info in install_order(args.packages):
        pkg(args.pkg, args.root, "install", str(path))
        cached = args.root / CACHE / f"{info['name'][0]}-{info['version'][0]}.pkg"
        cached.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, cached)
    pkg(args.pkg, args.root, "check")
    print(f"  {args.root}: {len(args.packages)} pacotes instalados")


if __name__ == "__main__":
    main()
