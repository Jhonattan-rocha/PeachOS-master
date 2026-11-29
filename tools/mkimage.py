#!/usr/bin/env python3
"""
PeachOS — gera a imagem de disco (build/os.img).

Layout do disco (um único volume FAT16, sem tabela de partições):

    setor 0                       bootloader (código nosso + BPB do mkfs.fat)
    setores 1 .. R-1              kernel.bin  (área "reservada" do FAT16)
    setores R ..                  FATs, diretório raiz e dados (arquivos)

Passos:
  1. cria um arquivo zerado do tamanho do disco;
  2. formata com mkfs.fat (FAT16, geometria real, ID e datas fixos para o
     build ser reproduzível);
  3. enxerta o bootloader: copia os bytes 0..2 (jmp) e 62..511 (código +
     assinatura 0xAA55) de boot.bin, preservando o BPB (3..61) que o
     mkfs.fat escreveu;
  4. grava o kernel a partir do setor 1, conferindo se cabe na área reservada;
  5. copia a árvore rootfs/ e os programas (em /BIN) com mtools.

Não usa `mount`, então não precisa de root e funciona dentro de container.
"""

from __future__ import annotations

import argparse
import os
import struct
import subprocess
import sys
from pathlib import Path

SECTOR = 512
DISK_SIZE_MIB = 32
RESERVED_SECTORS = 1024          # 512 KiB para bootloader + kernel
SECTORS_PER_CLUSTER = 4          # clusters de 2 KiB
ROOT_DIR_ENTRIES = 512
VOLUME_ID = "D1050000"
VOLUME_LABEL = "PEACHOS"

BPB_START, BPB_END = 3, 62       # bytes do BPB + BPB estendido (FAT16)


def die(msg: str) -> None:
    print(f"mkimage: erro: {msg}", file=sys.stderr)
    sys.exit(1)


def run(cmd: list[str]) -> None:
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
    result = subprocess.run(cmd, env=env, capture_output=True, text=True)
    if result.returncode != 0:
        die(f"comando falhou: {' '.join(cmd)}\n{result.stdout}{result.stderr}")


def read_bpb(image: Path) -> dict[str, int]:
    with image.open("rb") as f:
        sector0 = f.read(SECTOR)
    (bytes_per_sector, sectors_per_cluster, reserved, fats, root_entries,
     total16, _media, sectors_per_fat) = struct.unpack_from("<HBHBHHBH", sector0, 11)
    total32 = struct.unpack_from("<I", sector0, 32)[0]
    return {
        "bytes_per_sector": bytes_per_sector,
        "sectors_per_cluster": sectors_per_cluster,
        "reserved": reserved,
        "fats": fats,
        "root_entries": root_entries,
        "sectors_per_fat": sectors_per_fat,
        "total_sectors": total16 or total32,
    }


def splice_bootloader(image: Path, boot: bytes) -> None:
    if len(boot) != SECTOR or boot[510:512] != b"\x55\xAA":
        die(f"bootloader inválido: {len(boot)} bytes (esperado 512 com assinatura 0xAA55)")
    with image.open("r+b") as f:
        sector0 = bytearray(f.read(SECTOR))
        sector0[0:BPB_START] = boot[0:BPB_START]
        sector0[BPB_END:SECTOR] = boot[BPB_END:SECTOR]
        f.seek(0)
        f.write(sector0)


def write_kernel(image: Path, kernel: bytes, reserved: int) -> None:
    capacity = (reserved - 1) * SECTOR
    if len(kernel) > capacity:
        die(f"kernel com {len(kernel)} bytes não cabe nos {reserved - 1} "
            f"setores reservados ({capacity} bytes); aumente RESERVED_SECTORS")
    with image.open("r+b") as f:
        f.seek(SECTOR)
        f.write(kernel)


def add_file(image: Path, spec: str, known_dirs: set[str]) -> None:
    """DESTINO=ORIGEM: cria os diretórios pais que faltarem e copia."""
    if "=" not in spec:
        die(f"--add espera DESTINO=ORIGEM, veio '{spec}'")
    dest, src = spec.split("=", 1)
    parts = dest.strip("/").split("/")
    for i in range(1, len(parts)):
        directory = "/".join(parts[:i])
        if directory.upper() not in known_dirs:
            run(["mmd", "-i", str(image), f"::/{directory}"])
            known_dirs.add(directory.upper())
    run(["mcopy", "-i", str(image), "-o", src, f"::/{'/'.join(parts)}"])


def copy_tree(image: Path, src: Path, dest: str) -> int:
    """Copia src/ recursivamente para dest no volume. Devolve nº de arquivos."""
    count = 0
    for path in sorted(src.rglob("*")):
        rel = path.relative_to(src).as_posix()
        target = f"{dest}/{rel}".replace("//", "/")
        if path.is_dir():
            run(["mmd", "-i", str(image), f"::{target}"])
        elif path.is_file():
            run(["mcopy", "-i", str(image), "-o", str(path), f"::{target}"])
            count += 1
    return count


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--boot", required=True, type=Path)
    parser.add_argument("--kernel", required=True, type=Path)
    parser.add_argument("--rootfs", type=Path)
    parser.add_argument("--programs", nargs="*", type=Path, default=[])
    parser.add_argument("--add", action="append", default=[], metavar="DESTINO=ORIGEM",
                        help="copia ORIGEM para DESTINO no disco (cria os diretórios)")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()

    boot = args.boot.read_bytes()
    kernel = args.kernel.read_bytes()

    tmp = args.output.with_suffix(".img.tmp")
    tmp.unlink(missing_ok=True)
    with tmp.open("wb") as f:
        f.truncate(DISK_SIZE_MIB * 1024 * 1024)

    run(["mkfs.fat", "-F", "16", "-S", str(SECTOR), "-s", str(SECTORS_PER_CLUSTER),
         "-R", str(RESERVED_SECTORS), "-r", str(ROOT_DIR_ENTRIES), "-a",
         "-n", VOLUME_LABEL, "-i", VOLUME_ID, "-M", "0xF8", "-D", "0x80",
         "-h", "0", "--invariant", str(tmp)])

    bpb = read_bpb(tmp)
    if bpb["bytes_per_sector"] != SECTOR:
        die(f"setor de {bpb['bytes_per_sector']} bytes; o kernel só suporta {SECTOR}")

    splice_bootloader(tmp, boot)
    write_kernel(tmp, kernel, bpb["reserved"])

    files = 0
    known_dirs: set[str] = set()
    if args.rootfs and args.rootfs.is_dir():
        files += copy_tree(tmp, args.rootfs, "")
        known_dirs |= {p.relative_to(args.rootfs).as_posix().upper()
                       for p in args.rootfs.rglob("*") if p.is_dir()}
    if args.programs:
        run(["mmd", "-i", str(tmp), "::/BIN"])
        known_dirs.add("BIN")
        for program in args.programs:
            name = program.name.upper()
            run(["mcopy", "-i", str(tmp), "-o", str(program), f"::/BIN/{name}"])
            files += 1
    for spec in args.add:
        add_file(tmp, spec, known_dirs)
        files += 1

    run(["fsck.fat", "-n", str(tmp)])
    tmp.replace(args.output)

    data_sectors = (bpb["total_sectors"] - bpb["reserved"]
                    - bpb["fats"] * bpb["sectors_per_fat"]
                    - bpb["root_entries"] * 32 // SECTOR)
    clusters = data_sectors // bpb["sectors_per_cluster"]
    used = len(kernel) / ((bpb["reserved"] - 1) * SECTOR) * 100
    print(f"  {args.output}: {DISK_SIZE_MIB} MiB, FAT16, {clusters} clusters de "
          f"{bpb['sectors_per_cluster'] * SECTOR} B, kernel {len(kernel)} B "
          f"({used:.0f}% da área reservada), {files} arquivos")


if __name__ == "__main__":
    main()
