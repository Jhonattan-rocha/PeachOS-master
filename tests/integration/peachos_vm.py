"""
Controla uma VM do PeachOS no QEMU pela porta serial.

O kernel espelha toda a saída da tela na COM1 e trata o que chega pela
COM1 como teclado. Com `-serial stdio`, o stdin/stdout do QEMU viram o
"terminal" do sistema — é assim que os testes digitam comandos e leem o
resultado, sem precisar de interface gráfica.
"""

from __future__ import annotations

import os
import re
import select
import shutil
import subprocess
import tempfile
from typing import Callable
import time
from pathlib import Path

# "0:/DOCS> ". Sem âncora de fim de texto: um programa em segundo plano pode
# escrever logo depois do prompt. '[' e ']' não existem em nomes FAT, então
# a saída do `blank` ("[X 3] ") não é confundida com um prompt.
PROMPT = re.compile(r"\d:/[^\n>\[\]]*> ")
ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")
ANSI_PARTIAL = re.compile(r"\x1b(\[[0-9;]*)?$")   # sequência ainda chegando


class VMError(AssertionError):
    pass


class PeachVM:
    def __init__(self, image: Path, qemu: str = "qemu-system-i386", keep_image: bool = False,
                 extra_args: list[str] | None = None,
                 disks: dict[int, Path | Callable[[Path], None]] | None = None,
                 net: str = "user", capture: bool = False, hostfwd: list[str] | None = None):
        """disks: discos extras por posição IDE (1 = primário escravo, 2 e 3 =
        secundário mestre/escravo). Cada um é uma imagem a copiar ou uma
        função que fabrica a imagem no caminho recebido.

        net: "user" (e1000 na rede do QEMU, com DHCP), "isolada" (e1000
        num hub sem mais ninguém: ninguém responde) ou "none" (sem placa).
        capture: grava o tráfego da placa em self.pcap.
        hostfwd: portas do host encaminhadas ao PeachOS (rede "user"), no
        formato do QEMU: "udp:127.0.0.1:15007-:7" (host 15007 → PeachOS 7)."""
        self.workdir = Path(tempfile.mkdtemp(prefix="peachos-test-"))
        self.image = self.workdir / "os.img"
        shutil.copy(image, self.image)       # cada sessão escreve na sua cópia
        self.disks: dict[int, Path] = {}
        drives: list[str] = []
        for index, source in sorted((disks or {}).items()):
            copy = self.workdir / f"disk{index}.img"
            if callable(source):
                source(copy)
            else:
                shutil.copy(source, copy)
            self.disks[index] = copy
            drives += ["-drive", f"file={copy},format=raw,if=ide,index={index}"]
        self.pcap = self.workdir / "rede.pcap"
        if net == "none":
            network = ["-nic", "none"]
        else:
            backend = "user,id=rede" if net == "user" else "hubport,id=rede,hubid=0"
            for rule in hostfwd or []:
                backend += f",hostfwd={rule}"
            network = ["-netdev", backend, "-device", "e1000,netdev=rede"]
            if capture:
                network += ["-object", f"filter-dump,id=captura,netdev=rede,file={self.pcap}"]
        self.keep_image = keep_image
        self.raw = ""                         # tudo que a serial mandou
        self.output = ""                      # o mesmo, sem sequências ANSI
        self.proc = subprocess.Popen(
            [qemu, "-m", "128M",
             "-drive", f"file={self.image},format=raw,if=ide,index=0",
             "-display", "none", "-serial", "stdio", "-monitor", "none",
             "-device", "isa-debug-exit,iobase=0xf4,iosize=0x04", "-no-reboot",
             *drives, *network, *(extra_args or [])],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        )
        os.set_blocking(self.proc.stdout.fileno(), False)

    # ------------------------------------------------------------------ I/O
    def _read_available(self, timeout: float) -> str:
        ready, _, _ = select.select([self.proc.stdout], [], [], timeout)
        if not ready:
            return ""
        data = self.proc.stdout.read() or b""
        self.raw += data.decode("latin-1").replace("\r", "")
        # Filtra o texto acumulado: uma sequência pode chegar partida em
        # duas leituras. O que já foi filtrado não muda (só o final cresce).
        self.output = ANSI_PARTIAL.sub("", ANSI.sub("", self.raw))
        return data.decode("latin-1")

    def wait_for(self, pattern: str | re.Pattern, timeout: float = 15.0, start: int = 0) -> re.Match:
        regex = re.compile(pattern) if isinstance(pattern, str) else pattern
        deadline = time.monotonic() + timeout
        while True:
            match = regex.search(self.output, start)
            if match:
                return match
            if self.proc.poll() is not None:
                self._read_available(0)
                match = regex.search(self.output, start)
                if match:
                    return match
                raise VMError(f"QEMU terminou (código {self.proc.returncode}) esperando "
                              f"{regex.pattern!r}.\nSaída final:\n{self.output[-1500:]}")
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise VMError(f"tempo esgotado esperando {regex.pattern!r}.\n"
                              f"Saída final:\n{self.output[-1500:]}")
            self._read_available(min(remaining, 0.2))

    def send(self, text: str) -> None:
        # Devagar o bastante para a FIFO da UART emulada não transbordar.
        for i in range(0, len(text), 8):
            self.proc.stdin.write(text[i:i + 8].encode("latin-1"))
            self.proc.stdin.flush()
            time.sleep(0.01)

    def boot(self, timeout: float = 30.0) -> str:
        self.wait_for(PROMPT, timeout)
        return self.output

    def run(self, command: str, timeout: float = 15.0) -> str:
        """Digita um comando e devolve a saída dele (sem eco nem prompt).

        O eco do que foi digitado termina na quebra de linha que o shell
        imprime ao receber o Enter; a saída do comando vai dali até o próximo
        prompt. (Com teclas de edição, o eco não é igual ao texto enviado.)
        """
        start = len(self.output)
        self.send(command + "\n")
        newline = self.wait_for(r"\n", timeout, start=start)
        match = self.wait_for(PROMPT, timeout, start=newline.end())
        return self.output[newline.end():match.start()]

    def poweroff(self, timeout: float = 15.0) -> int:
        self.send("poweroff\n")
        return self.wait_exit(timeout)

    def wait_exit(self, timeout: float = 15.0) -> int:
        try:
            self.proc.wait(timeout)
        except subprocess.TimeoutExpired:
            raise VMError("a VM não desligou a tempo")
        self._read_available(0)
        return self.proc.returncode

    def close(self) -> None:
        if self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait()
        if not self.keep_image:
            shutil.rmtree(self.workdir, ignore_errors=True)

    def __enter__(self) -> "PeachVM":
        return self

    def __exit__(self, *exc) -> None:
        self.close()
