#!/usr/bin/env python3
"""
Gera pacotes de teste para tests/unit/test_pkg_archive.c.

    python3 pkg_fixtures.py DIRETÓRIO

good.pkg vem do mkpkg.py de verdade (o leitor em C precisa entender o que o
gerador em Python escreve). Os bad_*.pkg são montados à mão para cobrir
cada defesa do leitor.
"""

import hashlib
import io
import subprocess
import sys
import tarfile
from pathlib import Path

out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
root = Path(__file__).resolve().parents[2]

HELLO = bytes(range(256)) * 20               # binário com todos os bytes
README = "Leia-me: instalado pelo pkg\n".encode()
MANIFEST = b"format = 1\nname = hello\nversion = 1.0.0-1\narch = i686\nabi = 1\n"

src = out / "src"
src.mkdir(exist_ok=True)
(src / "hello.elf").write_bytes(HELLO)
(src / "leia-me.txt").write_bytes(README)
(src / "vazio.conf").write_bytes(b"")

subprocess.run([sys.executable, str(root / "tools/mkpkg.py"),
                "--name", "hello", "--version", "1.0.0-1", "--description", "teste",
                "--depend", "libfoo>=2.0",
                "--file", f"BIN/hello.elf={src / 'hello.elf'}",
                "--file", f"SHARE/hello/Leia me.txt={src / 'leia-me.txt'}",
                "--file", f"ETC/vazio.conf={src / 'vazio.conf'}",
                "-o", str(out / "good.pkg")], check=True)


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def files_line(path: str, data: bytes) -> str:
    return f"f {sha(data)} {len(data)} {path}\n"


def make(name, members, fmt=tarfile.USTAR_FORMAT):
    """members: (nome, bytes | None=diretório | ('link', alvo))"""
    with tarfile.open(out / name, "w", format=fmt) as tar:
        for member, data in members:
            info = tarfile.TarInfo(member)
            if data is None:
                info.type = tarfile.DIRTYPE
                tar.addfile(info)
            elif isinstance(data, tuple):
                info.type = tarfile.SYMTYPE
                info.linkname = data[1]
                tar.addfile(info)
            else:
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))


ok_files = files_line("BIN/x", b"abc").encode()

# formato GNU (magic "ustar  ") com conteúdo válido
make("gnu.pkg", [(".PKGINFO", MANIFEST), (".FILES", ok_files), ("BIN/x", b"abc")],
     fmt=tarfile.GNU_FORMAT)

# defesas de caminho
make("bad_traversal.pkg", [(".PKGINFO", MANIFEST), (".FILES", ok_files), ("../x", b"abc")])
make("bad_absolute.pkg", [(".PKGINFO", MANIFEST), (".FILES", ok_files), ("/BIN/x", b"abc")])
make("bad_symlink.pkg", [(".PKGINFO", MANIFEST), (".FILES", ok_files), ("BIN/x", ("link", "/etc/passwd"))])
make("bad_files_path.pkg", [(".PKGINFO", MANIFEST), (".FILES", files_line("../../x", b"abc").encode()),
                            ("BIN/x", b"abc")])

# PAX: o tarfile grava um cabeçalho estendido 'x' para nomes não ASCII
make("bad_pax.pkg", [(".PKGINFO", MANIFEST), (".FILES", ok_files), ("BIN/çã", b"abc")],
     fmt=tarfile.PAX_FORMAT)

# estrutura do pacote
make("bad_order.pkg", [(".FILES", ok_files), (".PKGINFO", MANIFEST), ("BIN/x", b"abc")])
make("bad_nofiles.pkg", [(".PKGINFO", MANIFEST), ("BIN/x", b"abc")])
make("bad_unlisted.pkg", [(".PKGINFO", MANIFEST), (".FILES", ok_files), ("BIN/x", b"abc"), ("BIN/y", b"z")])
make("bad_missing.pkg", [(".PKGINFO", MANIFEST), (".FILES", ok_files + files_line("BIN/y", b"z").encode()),
                         ("BIN/x", b"abc")])
make("bad_checksum.pkg", [(".PKGINFO", MANIFEST), (".FILES", ok_files), ("BIN/x", b"abd")])
make("bad_future.pkg", [(".PKGINFO", MANIFEST.replace(b"format = 1", b"format = 2")),
                        (".FILES", ok_files), ("BIN/x", b"abc")])
make("bad_manifest.pkg", [(".PKGINFO", MANIFEST.replace(b"hello", b"Hello")),
                          (".FILES", ok_files), ("BIN/x", b"abc")])

# bytes estragados: o cabeçalho do .FILES (byte 1024: '.' vira '/') e um
# pacote cortado no meio do último arquivo
good = (out / "good.pkg").read_bytes()
(out / "bad_header.pkg").write_bytes(good[:1024] + bytes([good[1024] ^ 1]) + good[1025:])
(out / "bad_truncated.pkg").write_bytes(good[: len(good) - 1500])
