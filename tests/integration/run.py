#!/usr/bin/env python3
"""
Testes de integração do PeachOS: o sistema inteiro rodando no QEMU.

Cada teste boota uma VM nova (sobre uma CÓPIA de build/os.img), conversa com
o shell pela serial e confere a saída. Sem dependências além da biblioteca
padrão do Python.

    ./peach test-int                      # todos
    python3 tests/integration/run.py -k crash   # só os que contêm "crash"
"""

from __future__ import annotations

import argparse
import re
import socket
import subprocess
import sys
import time
import traceback
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import pcap  # noqa: E402
from peachos_vm import PeachVM, VMError  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]

TESTS = []


def test(fn=None, *, qemu_args: tuple[str, ...] = (), disks: dict | None = None,
         net: str = "user", capture: bool = False, udp_forward: tuple[int, ...] = ()):
    """Registra um teste. `qemu_args` muda a máquina virtual; `disks` liga
    discos extras por posição IDE: o nome de uma imagem do build
    ("disk1.img") ou uma função que fabrica a imagem. `udp_forward`: portas
    UDP do PeachOS que o host alcança (vm.host_port[porta] diz por onde)."""
    def register(f):
        f.qemu_args = list(qemu_args)
        f.disks = dict(disks or {})
        f.net = net
        f.capture = capture
        f.udp_forward = tuple(udp_forward)
        TESTS.append(f)
        return f
    return register(fn) if fn else register


def expect(condition: bool, message: str, output: str = "") -> None:
    if not condition:
        raise VMError(message + (f"\n--- saída ---\n{output}" if output else ""))


def contains(output: str, *needles: str) -> None:
    for needle in needles:
        expect(needle in output, f"esperava encontrar {needle!r}", output)


def free_udp_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def mem_used_kib(vm: PeachVM) -> int:
    out = vm.run("mem")
    match = re.search(r"(\d+) KiB usados", out)
    expect(match is not None, "saída inesperada do mem", out)
    return int(match.group(1))


# ---------------------------------------------------------------------------
# Testes
# ---------------------------------------------------------------------------

@test
def boot_e_prompt(vm: PeachVM) -> None:
    contains(vm.output, "PeachOS 2.0.0", "[ok] disco 0: FAT16", "[ok] paginacao",
             "Bem-vindo ao PeachOS", "0:/> ")


@test
def comandos_internos(vm: PeachVM) -> None:
    contains(vm.run("help"), "Comandos internos", "mkdir dir...", "Ctrl+C")
    expect(vm.run("echo ola   mundo").strip() == "ola mundo", "echo")
    expect(vm.run('echo "com  aspas"').strip() == "com  aspas", "echo com aspas")
    expect(vm.run("pwd").strip() == "0:/", "pwd")
    contains(vm.run("uname"), "PeachOS 2.0.0 i686 (ABI 1,")
    contains(vm.run("naoexiste"), "comando nao encontrado")
    contains(vm.run("lsx"), "comando nao encontrado")          # U02: nada de prefixo


@test
def ls_e_cat(vm: PeachVM) -> None:
    contains(vm.run("ls"), "<DIR>     BIN", "<DIR>     DOCS")
    contains(vm.run("ls 0:/BIN"), "shell.elf", "hello.elf", "blank.elf", "crash.elf", "pkg.elf")
    contains(vm.run("cat DOCS/hello.txt"), "Ola do PeachOS!")
    contains(vm.run("cat DOCS"), "e um diretorio")
    contains(vm.run("cat nada.txt"), "nao encontrado")


@test
def programas_e_argumentos(vm: PeachVM) -> None:
    out = vm.run('hello um "dois tres"')
    contains(out, 'argv[0] = "hello"', 'argv[1] = "um"', 'argv[2] = "dois tres"',
             "[hello terminou com codigo 2]")
    expect(vm.run("status").strip() == "2", "status deveria ser 2")
    contains(vm.run("0:/BIN/hello.elf"), 'argv[0] = "0:/BIN/hello.elf"')


@test
def mkdir_nao_quebra_o_sistema(vm: PeachVM) -> None:
    """Regressão do bug F01: depois do mkdir, o ls voltava vazio."""
    expect(vm.run("mkdir TESTE").strip() == "", "mkdir deveria ser silencioso")
    for _ in range(3):
        contains(vm.run("ls"), "BIN", "DOCS", "TESTE")
    contains(vm.run("cat DOCS/hello.txt"), "Ola do PeachOS!")
    contains(vm.run("mkdir TESTE"), "ja existe")                 # F08: sem duplicatas
    contains(vm.run("mkdir teste"), "ja existe")
    expect(vm.run("mkdir TESTE/SUB/").strip() == "", "mkdir em subpasta")
    contains(vm.run("ls TESTE"), "SUB")


@test
def arquivos(vm: PeachVM) -> None:
    vm.run("mkdir A")
    vm.run("echo primeira linha > A/nota.txt")
    vm.run("echo segunda >> A/nota.txt")
    expect(vm.run("cat A/nota.txt") == "primeira linha\nsegunda\n", "conteúdo do arquivo")
    vm.run("ls > A/lista.txt")
    contains(vm.run("cat A/lista.txt"), "DOCS")
    vm.run("touch A/vazio.txt")
    out = vm.run("ls -l A")
    expect(re.search(r"\d{4}-\d\d-\d\d \d\d:\d\d\s+0  vazio\.txt", out) is not None,
           "ls -l com data e tamanho", out)
    contains(vm.run("rm A"), "nao esta vazio")
    for name in ("nota.txt", "lista.txt", "vazio.txt"):
        expect(vm.run(f"rm A/{name}").strip() == "", f"rm {name}")
    expect(vm.run("rm A").strip() == "", "rm de diretório vazio")
    expect("A" not in vm.run("ls").split(), "A deveria ter sumido")


@test
def mv_e_cp(vm: PeachVM) -> None:
    vm.run("mkdir ORIG")
    vm.run("echo dado > ORIG/a.txt")
    expect(vm.run("cp ORIG/a.txt ORIG/b.txt").strip() == "", "cp")
    expect(vm.run("cat ORIG/b.txt") == "dado\n", "conteúdo copiado")
    vm.run("mkdir DEST")
    expect(vm.run("mv ORIG/a.txt DEST").strip() == "", "mv para diretório")
    contains(vm.run("ls DEST"), "a.txt")
    expect("a.txt" not in vm.run("ls ORIG"), "a.txt deveria ter saído de ORIG")
    expect(vm.run("mv ORIG DEST/SUB").strip() == "", "mv de diretório")
    expect(vm.run("cat DEST/SUB/b.txt") == "dado\n", "conteúdo do diretório movido")
    contains(vm.run("mv DEST DEST/SUB/X"), "argumento invalido")
    contains(vm.run("cp DEST x"), "e um diretorio")
    vm.run("cp DOCS/hello.txt DEST")
    contains(vm.run("cat DEST/hello.txt"), "Ola do PeachOS!")
    vm.run("mv DEST/hello.txt DEST/ola.txt")
    contains(vm.run("ls DEST"), "ola.txt")
    expect(vm.poweroff() == 0, "poweroff")
    fsck = subprocess.run(["fsck.fat", "-n", str(vm.image)], capture_output=True, text=True)
    expect(fsck.returncode == 0, "fsck.fat depois de mv/cp", fsck.stdout + fsck.stderr)


@test
def edicao_e_historico(vm: PeachVM) -> None:
    """Teclas especiais chegam pela serial como sequências ANSI."""
    up, down, left, home, delete = "\x1b[A", "\x1b[B", "\x1b[D", "\x1b[H", "\x1b[3~"
    vm.run("echo um")
    vm.run("echo dois")
    expect(vm.run(up + up).strip() == "um", "↑↑ deveria repetir 'echo um'")
    expect(vm.run(up).strip() == "um", "a linha repetida também entra no histórico")
    expect(vm.run("echo abc" + left + left + "X").strip() == "aXbc", "inserir no meio")
    expect(vm.run("cho oi" + home + "e").strip() == "oi", "Home")
    expect(vm.run("echo abcd" + left + delete).strip() == "abc", "Delete")
    expect(vm.run("echo ab\bc").strip() == "ac", "Backspace")
    expect(vm.run("lixo\x15echo limpo").strip() == "limpo", "Ctrl+U")
    expect(vm.run("echo pendente" + up + down).strip() == "pendente", "↓ volta ao texto digitado")
    vm.run("ls > lista.txt")
    expect("\x1b" not in vm.run("cat lista.txt"), "ls redirecionado não grava cores")


@test
def nomes_longos(vm: PeachVM) -> None:
    """VFAT: espaços, caixa mista e nomes além do 8.3, do shell até o disco."""
    expect(vm.run('mkdir "Meus Documentos"').strip() == "", "mkdir com espaço")
    vm.run('echo leite e pao > "Meus Documentos/Lista de Compras.txt"')
    contains(vm.run('ls "Meus Documentos"'), "Lista de Compras.txt")
    vm.run('cd "meus documentos"')                         # sem diferenciar caixa
    # Como no Linux com FAT: o cwd guarda o caminho como foi digitado.
    expect(vm.run("pwd").strip() == "0:/meus documentos", "cwd como digitado")
    expect(vm.run('cat "lista de compras.txt"') == "leite e pao\n", "cat por nome longo")
    vm.run('mv "Lista de Compras.txt" pacote-1.0.0-1.pkg')
    contains(vm.run("ls"), "pacote-1.0.0-1.pkg")
    vm.run("cd /")
    contains(vm.run('mkdir "Meus Documentos"'), "ja existe")
    expect(vm.poweroff() == 0, "poweroff")
    fsck = subprocess.run(["fsck.fat", "-n", str(vm.image)], capture_output=True, text=True)
    expect(fsck.returncode == 0, "fsck.fat com nomes longos", fsck.stdout + fsck.stderr)
    env = {"MTOOLS_SKIP_CHECK": "1", "PATH": "/usr/bin:/bin"}
    mtype = subprocess.run(["mtype", "-i", str(vm.image), "::/Meus Documentos/pacote-1.0.0-1.pkg"],
                           capture_output=True, text=True, env=env)
    expect(mtype.stdout == "leite e pao\n", "mtools lê o nome longo", mtype.stdout + mtype.stderr)


@test
def diretorio_atual(vm: PeachVM) -> None:
    vm.run("mkdir X")
    vm.run("mkdir X/Y")
    vm.run("cd X/Y")
    expect(vm.run("pwd").strip() == "0:/X/Y", "cd relativo")
    vm.run("echo aqui > f.txt")
    vm.run("cd ..")
    expect(vm.run("pwd").strip() == "0:/X", "cd ..")
    contains(vm.run("cat Y/f.txt"), "aqui")
    contains(vm.run("cd naoexiste"), "nao encontrado")
    contains(vm.run("cd 0:/DOCS/hello.txt"), "nao e um diretorio")
    vm.run("cd /")
    expect(vm.run("pwd").strip() == "0:/", "cd /")


@test
def isolamento_de_falhas(vm: PeachVM) -> None:
    """Cada falha mata só o programa; o shell continua (bugs I01, I05, M04)."""
    cases = {
        "null": ("Page fault", "endereco 00000000", "codigo 142"),
        "kernel": ("Page fault", "endereco 00100000", "codigo 142"),
        "write": ("Page fault", "codigo 142"),
        "div": ("Divisao por zero", "codigo 128"),
        "priv": ("Protecao geral", "codigo 141"),
        "int": ("Protecao geral", "codigo 141"),
        "fpu": ("Erro de ponto flutuante", "codigo 144"),   # CR0.NE: #MF é a exceção 16
    }
    for kind, needles in cases.items():
        out = vm.run(f"crash {kind}")
        contains(out, "encerrado:", *needles)
        expect(vm.run("echo vivo").strip() == "vivo", f"shell morreu depois de crash {kind}")

    # SSE: numa CPU real, #XM (exceção 19, graças ao CR4.OSXMMEXCPT). O QEMU
    # sem KVM não implementa a #XM e só marca a flag no MXCSR; o crash avisa.
    out = vm.run("crash sse")
    expect(("Excecao SIMD" in out and "codigo 147" in out) or "foi registrada (MXCSR=1d84)" in out,
           "crash sse: nem #XM nem a flag ZE no MXCSR", out)


@test
def multitarefa(vm: PeachVM) -> None:
    contains(vm.run("blank X &"), "em segundo plano")
    contains(vm.run("blank Y &"), "em segundo plano")
    time.sleep(1.5)
    ps = vm.run("ps")
    expect(ps.count("blank.elf") == 2, "dois blank no ps", ps)
    contains(vm.output, "[X 1]", "[Y 1]")
    for pid in re.findall(r"^\s*(\d+)\s+0\s+\S+\s+\d+ K\s+blank\.elf", ps, re.M):
        vm.run(f"kill {pid}")
    expect("blank" not in vm.run("ps"), "blank deveria ter morrido")
    contains(vm.run("kill 0"), "nao permitida")                  # o init não morre


@test
def ctrl_c(vm: PeachVM) -> None:
    start = len(vm.output)
    vm.send("blank\n")
    vm.wait_for(r"\[blank 1\]", 10, start)
    vm.send("\x03")
    vm.wait_for(r"terminou com codigo 130", 10, start)
    expect(vm.run("echo depois").strip() == "depois", "shell depois do Ctrl+C")


@test
def sleep_usa_o_timer(vm: PeachVM) -> None:
    began = time.monotonic()
    vm.run("sleep 1000")
    elapsed = time.monotonic() - began
    expect(0.9 <= elapsed < 5, f"sleep 1000 levou {elapsed:.2f}s")


@test
def exit_recria_o_shell(vm: PeachVM) -> None:
    start = len(vm.output)
    vm.send("exit\n")
    vm.wait_for("Bem-vindo ao PeachOS", 10, start)
    vm.wait_for(r"0:/> ", 10, start)
    expect(vm.run("pwd").strip() == "0:/", "shell novo funcionando")


@test
def sem_vazamento_de_memoria(vm: PeachVM) -> None:
    """U01/F03: o original vazava páginas a cada comando."""
    vm.run("hello aquecimento")
    before = mem_used_kib(vm)
    for i in range(8):
        vm.run(f"hello {i}")
        vm.run("ls BIN")
        vm.run(f"mkdir D{i}")
        vm.run(f"echo {i} > D{i}/f.txt")
        vm.run(f"cat D{i}/f.txt")
        vm.run(f"rm D{i}/f.txt")
        vm.run(f"rm D{i}")
        vm.run("crash null")
    after = mem_used_kib(vm)
    expect(after == before, f"memória do kernel: {before} KiB antes, {after} KiB depois")


@test
def selftest_malloc(vm: PeachVM) -> None:
    """Heap de usuário (sbrk): milhares de blocos, esgotamento e devolução."""
    before = mem_used_kib(vm)
    out = vm.run("selftest malloc", timeout=60)
    contains(out, "malloc   ok", " 0 falhas")
    after = mem_used_kib(vm)
    expect(after == before, f"páginas do heap não voltaram: {before} → {after} KiB")


@test
def selftest_arquivos(vm: PeachVM) -> None:
    """FILE*: fprintf/fgets/fread/fwrite/fseek/ftell contra o disco real."""
    out = vm.run("selftest files", timeout=60)
    contains(out, "files    ok", " 0 falhas")


def desliga_e_confere_disco(vm: PeachVM) -> None:
    """Desliga pelo ACPI e passa o fsck.fat do Linux na imagem."""
    code = vm.poweroff()
    expect(code == 0, f"QEMU saiu com {code} (esperado 0 = ACPI poweroff)")
    fsck = subprocess.run(["fsck.fat", "-n", str(vm.image)], capture_output=True, text=True)
    expect(fsck.returncode == 0, "fsck.fat encontrou problemas", fsck.stdout + fsck.stderr)


@test
def fpu_e_sse_por_processo(vm: PeachVM) -> None:
    """Cada processo tem os seus registradores x87/SSE: o selftest os enche,
    dorme enquanto outro processo suja a FPU sem parar, e confere que nada
    mudou; também confere que um processo novo começa limpo (rodando duas
    vezes, a 2ª veria os restos da 1ª)."""
    contains(vm.output, "[ok] FPU e SSE")
    for _ in range(2):
        contains(vm.run("selftest fpu", timeout=60), "fpu      ok", " 0 falhas")
    out = vm.run("ps")
    expect("selftest" not in out, "o processo barulhento precisa ter sido morto", out)


@test(qemu_args=("-cpu", "qemu32,-fxsr,-sse,-sse2"))
def cpu_sem_fxsave(vm: PeachVM) -> None:
    """Sem FXSAVE não dá para trocar o estado da FPU com segurança: o kernel
    a desliga (CR0.EM), avisa no boot, e só quem tenta usar ponto flutuante
    é encerrado."""
    contains(vm.output, "[aviso] CPU sem FXSAVE: ponto flutuante desligado")
    contains(vm.run("crash fpu"), "Coprocessador ausente", "codigo 135")   # CR0.EM: #NM
    contains(vm.run("selftest fpu", timeout=30), "encerrado", "codigo 134")   # fxsave: #UD
    contains(vm.run("hello"), "Ola do PeachOS")
    contains(vm.run("selftest malloc", timeout=60), "malloc   ok")


def fsck_ok(image: Path) -> None:
    fsck = subprocess.run(["fsck.fat", "-n", str(image)], capture_output=True, text=True)
    expect(fsck.returncode == 0, f"fsck.fat encontrou problemas em {image.name}",
           fsck.stdout + fsck.stderr)


@test(disks={1: "disk1.img"})
def segundo_disco(vm: PeachVM) -> None:
    """1:/ no primário escravo, como no ./peach run. Os dois volumes têm um
    setor 0 (o BPB) diferente: se o cache de setores não separasse os
    discos, o 1:/ seria montado com o BPB do 0:/."""
    contains(vm.output, '[ok] disco 0: FAT16 "PEACHOS", 32 MiB (primario, mestre)',
             '[ok] disco 1: FAT16 "DADOS", 16 MiB (primario, escravo)')
    contains(vm.run("disks"), "0:/", "PEACHOS", "1:/", "DADOS", "primario, escravo", "QEMU HARDDISK")
    contains(vm.run("ls 1:/REPO"), "INDEX", "hello-2.0.0-1.pkg", "frase-1.0.0-1.pkg")

    vm.run("echo no disco um > 1:/nota.txt")
    vm.run("echo no disco zero > 0:/nota.txt")
    contains(vm.run("cat 1:/nota.txt"), "no disco um")
    contains(vm.run("cat 0:/nota.txt"), "no disco zero")
    vm.run("cd 1:/REPO")
    expect(vm.run("pwd").strip() == "1:/REPO", "cd para o disco 1")
    contains(vm.run("mv 1:/nota.txt 0:/movida.txt"), "discos diferentes")
    vm.run("cp 1:/nota.txt 0:/copia.txt")
    contains(vm.run("cat 0:/copia.txt"), "no disco um")

    # Instalar a partir do outro disco: o pacote vem do 1:/, o diário e os
    # arquivos ficam no 0:/.
    contains(vm.run("pkg remove hello", timeout=30), "removido")
    contains(vm.run("pkg install 1:/REPO/hello-2.0.0-1.pkg", timeout=60), "hello 2.0.0-1 instalado")
    contains(vm.run("hello"), "Ola do PeachOS")

    desliga_e_confere_disco(vm)
    fsck_ok(vm.disks[1])
    env = {"MTOOLS_SKIP_CHECK": "1", "PATH": "/usr/bin:/bin"}
    mtype = subprocess.run(["mtype", "-i", str(vm.disks[1]), "::/nota.txt"],
                           capture_output=True, text=True, env=env)
    expect(mtype.stdout == "no disco um\n", "mtype leu outro conteúdo", mtype.stdout + mtype.stderr)


@test(disks={3: "disk1.img"})
def disco_no_secundario_escravo(vm: PeachVM) -> None:
    """O QEMU põe um CD-ROM (ATAPI) no secundário mestre, que o driver
    ignora. O disco no secundário escravo vira o 1:/: a numeração segue a
    ordem em que os discos aparecem."""
    contains(vm.output, '[ok] disco 1: FAT16 "DADOS", 16 MiB (secundario, escravo)')
    expect("disco 2" not in vm.output, "o CD-ROM não pode virar disco", vm.output)
    contains(vm.run("ls 1:/REPO"), "hello-2.0.0-1.pkg")


def disco_zerado(path: Path) -> None:
    with path.open("wb") as f:
        f.truncate(4 * 1024 * 1024)


def volume_cortado(path: Path) -> None:
    """FAT16 de 16 MiB cortado para 8 MiB: o BPB promete setores que não existem."""
    subprocess.run(["mkfs.fat", "-C", "-F", "16", "-n", "CORTADO", str(path), "16384"],
                   check=True, capture_output=True)
    with path.open("r+b") as f:
        f.truncate(8 * 1024 * 1024)


@test(disks={1: disco_zerado, 3: volume_cortado})
def discos_sem_volume_valido(vm: PeachVM) -> None:
    """Disco sem sistema de arquivos e volume maior que o disco: o boot
    avisa, o disco aparece no `disks`, e o sistema segue normal."""
    contains(vm.output,
             "[aviso] disco 1: 4 MiB (primario, escravo), sem sistema de arquivos reconhecido",
             "[fat16] disco 2: o volume diz ter 32768 setores, mas o disco tem 16384",
             "[aviso] disco 2: 8 MiB (secundario, escravo), sem sistema de arquivos reconhecido")
    contains(vm.run("ls 1:/"), "sistema de arquivos nao suportado")
    contains(vm.run("ls 5:/"), "dispositivo inexistente")
    contains(vm.run("disks"), "1:/", "2:/", "secundario, escravo")
    contains(vm.run("ls 0:/"), "BIN")


# O prompt depois de uma saída (começa numa linha nova).
PROMPT_AFTER_OUTPUT = re.compile(r"\n\d:/[^\n>\[\]]*> ")

GUEST_MAC = "52:54:00:12:34:56"   # o MAC padrão do e1000 do QEMU
SLIRP_MAC = "52:55:0a:00:02:02"   # o "gateway" da rede user do QEMU


@test(capture=True)
def rede_dhcp_e_arp(vm: PeachVM) -> None:
    """A placa (e1000), o DHCP e o ARP de verdade, contra a rede do QEMU. O
    tráfego gravado em pcap é conferido aqui, com checksums calculados em
    Python, independentes dos do kernel."""
    contains(vm.output, "[ok] PCI:", f"[ok] rede: e1000 {GUEST_MAC} (PCI 00:03.0, IRQ 11)",
             "[ok] rede: 10.0.2.15/24, gateway 10.0.2.2 (52:55:0a:00:02:02), DNS 10.0.2.3 (DHCP)")
    contains(vm.run("echo vivo"), "vivo")
    desliga_e_confere_disco(vm)

    packets = pcap.read(vm.pcap)
    expect(all(p.checksums_ok for p in packets), "checksum errado num pacote")
    dhcp = [p for p in packets if p.kind == "dhcp"]
    ours = [p for p in dhcp if p.src_mac == GUEST_MAC]
    expect(ours and all(p.fields["op"] == 1 and p.fields["chaddr"] == GUEST_MAC for p in ours),
           "o PeachOS deveria mandar BOOTREQUESTs com o próprio MAC")
    expect(ours[0].fields["type"] == 1 and ours[-1].fields["type"] == 3, "DISCOVER... depois REQUEST")
    expect(len({p.fields["xid"] for p in dhcp}) == 1, "uma transação só (o mesmo xid)")
    request = ours[-1]
    expect(request.fields["options"][50] == bytes([10, 0, 2, 15]), "REQUEST pede o IP oferecido")
    expect(request.fields["options"][54] == bytes([10, 0, 2, 2]), "REQUEST nomeia o servidor")
    expect(any(p.fields["type"] == 5 and p.fields["yiaddr"] == "10.0.2.15" for p in dhcp), "ACK")

    arp = [p for p in packets if p.kind == "arp"]
    asked = [p for p in arp if p.src_mac == GUEST_MAC and p.fields["oper"] == 1]
    expect(asked and asked[0].fields["spa"] == "10.0.2.15" and asked[0].fields["tpa"] == "10.0.2.2",
           "ARP: quem tem 10.0.2.2? responda a 10.0.2.15")
    expect(any(p.src_mac == SLIRP_MAC and p.fields["oper"] == 2 for p in arp), "resposta do ARP")
    expect(packets.index(request) < packets.index(asked[0]), "o ARP vem depois do DHCP")


@test(net="isolada", capture=True)
def rede_sem_servidor_dhcp(vm: PeachVM) -> None:
    """Uma placa num hub sem mais ninguém: o boot espera 3 s, avisa e segue;
    o DHCP continua tentando em segundo plano, com espera dobrando."""
    contains(vm.output, "[aviso] rede: nenhum servidor DHCP respondeu; continuo tentando")
    contains(vm.run("hello"), "Ola do PeachOS")
    time.sleep(6)
    vm.poweroff()
    discovers = [p for p in pcap.read(vm.pcap) if p.kind == "dhcp"]
    expect(len(discovers) >= 4 and all(p.fields["type"] == 1 for p in discovers),
           f"esperava 4+ DISCOVERs, vieram {len(discovers)}")
    gaps = [b.time - a.time for a, b in zip(discovers, discovers[1:])][:3]
    for gap, expected in zip(gaps, (1, 2, 4)):
        expect(abs(gap - expected) < 0.5, f"intervalos {gaps}, esperava 1, 2, 4 s")


@test(net="none")
def sem_placa_de_rede(vm: PeachVM) -> None:
    """Sem placa, o boot avisa e o resto funciona; o loopback também."""
    contains(vm.output, "[aviso] rede: nenhuma placa e1000")
    contains(vm.run("hello"), "Ola do PeachOS")
    out = vm.run("ifconfig")
    expect(out.strip() == "lo    inet 127.0.0.1/8 (loopback)", "sem placa, só o loopback", out)
    contains(vm.run("udp send 10.0.2.2 7 oi"), "udp: sendto: rede inacessivel", "codigo 2")
    contains(vm.run("selftest sockets", timeout=60), "sockets  ok", " 0 falhas")


@test
def sockets_no_kernel(vm: PeachVM) -> None:
    """As syscalls de socket pelo loopback, de dentro do PeachOS: erros,
    portas, connect, PEEK, prazo (SO_RCVTIMEO), bloqueio até outro processo
    mandar, e o socket fechado quando o processo sai."""
    contains(vm.run("selftest sockets", timeout=60), "sockets  ok", " 0 falhas")
    out = vm.run("ifconfig")
    contains(out, f"eth0  e1000  MAC {GUEST_MAC}  link ok",
             "inet 10.0.2.15/24  gateway 10.0.2.2  dns 10.0.2.3",
             "DHCP: servidor 10.0.2.2, emprestimo de 86400 s", "lo    inet 127.0.0.1/8")
    rx = re.search(r"rx (\d+) pacotes .*tx (\d+) pacotes", out)
    expect(rx is not None and int(rx.group(1)) >= 2 and int(rx.group(2)) >= 2, "contadores", out)


@test(capture=True, udp_forward=(7,))
def udp_com_o_host(vm: PeachVM) -> None:
    """UDP de verdade entre o PeachOS e um programa no host, nos dois
    sentidos. Na rede do QEMU, 10.0.2.2 é o host (o 127.0.0.1 dele)."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as server:
        server.bind(("127.0.0.1", 0))
        server.settimeout(10)
        port = server.getsockname()[1]

        # 1. PeachOS → host → PeachOS: o servidor de eco responde.
        start = len(vm.output)
        vm.send(f"udp send 10.0.2.2 {port} ola do PeachOS\n")
        data, peer = server.recvfrom(2048)
        server.sendto(b"eco: " + data, peer)
        vm.wait_for(PROMPT_AFTER_OUTPUT, start=start)
        expect(data == b"ola do PeachOS", f"o host recebeu {data!r}")
        contains(vm.output[start:], f"de 10.0.2.2:{port} (19 bytes): eco: ola do PeachOS")

        # 2. host → PeachOS → host: `udp echo` devolve a quem mandou.
        start = len(vm.output)
        vm.send("udp echo 7 2\n")
        vm.wait_for(r"escutando na porta 7", start=start)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as client:
            client.settimeout(10)
            for text in (b"vindo do host", bytes(range(256)) * 5):
                client.sendto(text, ("127.0.0.1", vm.host_port[7]))
                echo, _ = client.recvfrom(4096)
                expect(echo == text, f"eco diferente: {echo[:40]!r}...")
        vm.wait_for(PROMPT_AFTER_OUTPUT, start=start)
        contains(vm.output[start:], "(13 bytes): vindo do host", "(1280 bytes): ")

    # 3. No cabo: checksums certos (conferidos em Python) e a porta efêmera.
    vm.poweroff()
    udp = [p for p in pcap.read(vm.pcap) if p.kind == "udp"]
    expect(udp and all(p.checksums_ok for p in udp), "checksum errado num datagrama")
    sent = [p for p in udp if p.src_mac == GUEST_MAC and p.fields["data"] == b"ola do PeachOS"]
    expect(len(sent) == 1, "o datagrama do PeachOS no pcap")
    expect(49152 <= sent[0].fields["sport"] <= 65535 and sent[0].fields["dport"] == port,
           f"portas {sent[0].fields['sport']} → {sent[0].fields['dport']}")
    expect(sent[0].fields["src"] == "10.0.2.15" and sent[0].fields["dst"] == "10.0.2.2", "endereços")


@test
def pkg_sistema_instalado(vm: PeachVM) -> None:
    """O disco foi montado pelo pkg no Linux (--root): no PeachOS, o banco já
    sabe de quem é cada arquivo, e o SHA-256 de cada um confere."""
    out = vm.run("pkg list", timeout=30)
    contains(out, "base ", "shell ", "pkg ", "hello ", "selftest ", "2.0.0-1")
    expect(out.index("base") < out.index("hello") < out.index("shell"), "ordem alfabética", out)
    contains(vm.run("pkg owns 0:/BIN/shell.elf", timeout=30), "pertence a shell")
    contains(vm.run("pkg info shell", timeout=30), "Essencial     sim")
    contains(vm.run("pkg check", timeout=60), "tudo certo")
    expect(vm.run("pkg vercmp 1.0rc1 1.0").strip() == "-1", "vercmp")
    # Sem o disco do repositório (esta VM só tem o 0:/), o update explica.
    contains(vm.run("pkg update", timeout=30), "nao foi possivel abrir 1:/REPO/INDEX", "codigo 1")

    # Um executável alterado é denunciado pelo SHA-256.
    vm.run("echo estragado > 0:/BIN/blank.elf")
    contains(vm.run("pkg check blank", timeout=30), "0:/BIN/blank.elf modificado", "1 problema(s)",
             "codigo 1")


@test
def pkg_remove_e_reinstala(vm: PeachVM) -> None:
    """Instalar e remover dentro do PeachOS, com o pacote guardado em
    VAR/CACHE/PKG, e o disco consistente no fim."""
    cache = "0:/VAR/CACHE/PKG/hello-2.0.0-1.pkg"
    contains(vm.run(f"pkg verify {cache}", timeout=30), ": ok")
    contains(vm.run("pkg remove shell", timeout=30), "essencial", "codigo 1")
    contains(vm.run("pkg remove hello", timeout=30), "hello 2.0.0-1 removido")
    contains(vm.run("hello"), "comando nao encontrado")
    contains(vm.run("pkg owns 0:/BIN/hello.elf", timeout=30), "nenhum pacote")

    contains(vm.run(f"pkg install {cache}", timeout=60), "hello 2.0.0-1 instalado")
    contains(vm.run("hello a"), 'argv[1] = "a"')
    contains(vm.run(f"pkg install {cache}", timeout=60), "ja esta instalado", "codigo 1")
    contains(vm.run("pkg files hello", timeout=30), "0:/BIN/hello.elf")
    contains(vm.run("pkg check", timeout=60), "tudo certo")

    vm.run("echo lixo > ruim.pkg")
    contains(vm.run("pkg verify ruim.pkg"), "formato invalido", "codigo 1")
    desliga_e_confere_disco(vm)


def base_repo_size() -> str:
    """Quantos pacotes o build pôs no repositório base (build/repo)."""
    return f"base: {len(list((ROOT / 'build' / 'repo').glob('*.pkg')))} pacote(s)"


@test(disks={1: "disk1.img"})
def repositorio(vm: PeachVM) -> None:
    """O repositório no 1:/REPO: update, search, e `pkg install frase`
    instalando a dependência (frase-dados) antes, com o SHA-256 conferido
    contra o índice. frase e frase-dados não vêm na imagem."""
    contains(vm.run("frase"), "comando nao encontrado")
    contains(vm.run("pkg install frase", timeout=30), "rode 'pkg update'", "codigo 1")
    contains(vm.run("pkg update", timeout=60), f"{base_repo_size()} em 1:/REPO")
    contains(vm.run("pkg search frase", timeout=30), "base/frase 1.0.0-1", "base/frase-dados 1.0.0-1")
    contains(vm.run("pkg info frase", timeout=30), "Depende de    frase-dados", "Instalado     nao")

    out = vm.run("pkg install frase", timeout=120)
    contains(out, "plano: frase-dados 1.0.0-1, frase 1.0.0-1", "frase-dados 1.0.0-1 instalado",
             "frase 1.0.0-1 instalado")
    expect(out.index("frase-dados 1.0.0-1 instalado") < out.index("frase 1.0.0-1 instalado"),
           "a dependência é instalada antes", out)
    contains(vm.run("frase 0"), "Agua mole em pedra dura, tanto bate ate que fura.")
    contains(vm.run("frase 3"), "Devagar se vai ao longe.")
    contains(vm.run("pkg search frase", timeout=30), "frase 1.0.0-1 [instalado]")
    contains(vm.run("pkg install frase", timeout=30), "ja esta instalado", "codigo 1")
    contains(vm.run("pkg remove frase-dados", timeout=30), "necessario para: frase", "codigo 1")

    # Removido e instalado de novo: vem do cache (VAR/CACHE/PKG), sem baixar.
    contains(vm.run("pkg remove frase", timeout=30), "removido")
    out = vm.run("pkg install frase", timeout=120)
    contains(out, "frase 1.0.0-1 instalado")
    expect("baixando" not in out, "o pacote no cache deveria ser usado", out)

    contains(vm.run("pkg remove frase", timeout=30), "removido")
    contains(vm.run("pkg remove frase-dados", timeout=30), "removido")
    contains(vm.run("frase"), "comando nao encontrado")
    contains(vm.run("pkg check", timeout=60), "tudo certo")
    desliga_e_confere_disco(vm)
    fsck_ok(vm.disks[1])


def repositorio_novo(path: Path) -> None:
    """Disco com o repositório "novo": frase-dados 1.1.0-1 (um provérbio a
    mais) e pkg 2.0.0-2 (o mesmo programa, revisão nova), feitos com as
    ferramentas e os binários do build."""
    work = path.parent / "novo"
    data = work / "frase-dados" / "SHARE" / "frase"
    data.mkdir(parents=True)
    original = (ROOT / "packages/frase-dados/files/SHARE/frase/frases.txt").read_text()
    (data / "frases.txt").write_text(original + "Novo proverbio da versao 1.1.\n")
    pkgs = work / "pkgs"
    pkgs.mkdir()

    def run(*cmd: str) -> None:
        subprocess.run([sys.executable, *cmd], check=True, capture_output=True, cwd=ROOT)

    run("tools/mkpkg.py", "--name", "frase-dados", "--version", "1.1.0-1", "--license", "dominio-publico",
        "--description", "Proverbios populares para o programa frase",
        "--tree", str(work / "frase-dados"), "-o", str(pkgs / "frase-dados.pkg"))
    run("tools/mkpkg.py", "--info", "programs/pkg/package.info", "--version", "2.0.0-2",
        "--file", "BIN/pkg.elf=build/strip/pkg.elf", "-o", str(pkgs / "pkg.pkg"))
    run("tools/mkrepo.py", "--name", "novo", "--output", str(work / "repo"),
        str(pkgs / "frase-dados.pkg"), str(pkgs / "pkg.pkg"))
    run("tools/mkimage.py", "--label", "NOVO", "--size", "16", "--volume-id", "D1050002",
        "--tree", f"REPO={work / 'repo'}", "--output", str(path))


@test(disks={1: "disk1.img", 3: repositorio_novo})
def atualizacao(vm: PeachVM) -> None:
    """pkg upgrade: o repositório "novo" (2:/) tem versões mais novas do
    frase-dados e do próprio pkg, que se atualiza enquanto roda. O REPOS
    editado pelo usuário é mantido (o pacote não o mudou: nada de .pkgnew)."""
    contains(vm.run("pkg update", timeout=60), base_repo_size())
    contains(vm.run("pkg install frase", timeout=120), "frase 1.0.0-1 instalado")
    contains(vm.run("pkg upgrade", timeout=60), "tudo atualizado")

    # O usuário acrescenta o repositório novo, ANTES do base.
    vm.run("echo [novo] > 0:/ETC/PKG/REPOS")
    vm.run("echo origin = 2:/REPO >> 0:/ETC/PKG/REPOS")
    vm.run("echo [base] >> 0:/ETC/PKG/REPOS")
    vm.run("echo origin = 1:/REPO >> 0:/ETC/PKG/REPOS")
    contains(vm.run("pkg update", timeout=60), "novo: 2 pacote(s) em 2:/REPO", base_repo_size())
    contains(vm.run("pkg search frase", timeout=30), "novo/frase-dados 1.1.0-1 [instalado: 1.0.0-1]")

    out = vm.run("pkg upgrade", timeout=180)
    contains(out, "plano: frase-dados 1.0.0-1 -> 1.1.0-1, pkg 2.0.0-1 -> 2.0.0-2",
             "frase-dados 1.1.0-1 atualizado", "pkg 2.0.0-2 atualizado")
    expect("pkgnew" not in out, "o REPOS do usuário deveria ficar sem .pkgnew", out)
    contains(vm.run("frase 10"), "Novo proverbio da versao 1.1.")
    contains(vm.run("pkg info pkg", timeout=30), "Versao        2.0.0-2")
    contains(vm.run("cat 0:/ETC/PKG/REPOS"), "origin = 2:/REPO")
    contains(vm.run("pkg check", timeout=60), "0:/ETC/PKG/REPOS configuracao modificada (normal)",
             "tudo certo")
    contains(vm.run("pkg upgrade", timeout=60), "tudo atualizado")   # o pkg novo funciona
    desliga_e_confere_disco(vm)
    fsck_ok(vm.disks[1])
    fsck_ok(vm.disks[3])


@test
def pkg_recupera_queda_de_energia(vm: PeachVM) -> None:
    """O diário de transação no FAT16 de verdade (no host ele é testado em
    ext4). hello tem 1 arquivo: preparar (1), confirmar (2), BIN/ (3),
    mover o arquivo (4), registrar (5)."""
    cache = "0:/VAR/CACHE/PKG/hello-2.0.0-1.pkg"
    vm.run("pkg remove hello", timeout=30)

    # Antes da confirmação: a próxima execução descarta.
    contains(vm.run(f"pkg install {cache} --interrupt-after 1", timeout=60),
             "interrompido no passo 1", "codigo 1")
    out = vm.run("pkg list", timeout=30)
    contains(out, "descartando a operacao incompleta de 'hello'")
    expect("hello " not in out, "hello não pode aparecer instalado", out)

    # Depois da confirmação: a próxima execução termina.
    contains(vm.run(f"pkg install {cache} --interrupt-after 4", timeout=60),
             "interrompido no passo 4", "codigo 1")
    contains(vm.run("pkg list", timeout=30), "concluindo a instalacao interrompida de 'hello'",
             "hello ")
    contains(vm.run("hello"), "Recebi 1 argumento")

    # Remoção: a confirmação é tirar o registro do banco (passo 1).
    contains(vm.run("pkg remove hello --interrupt-after 1", timeout=60), "interrompido", "codigo 1")
    contains(vm.run("pkg check", timeout=60), "concluindo a remocao interrompida de 'hello'",
             "tudo certo")
    contains(vm.run("hello"), "comando nao encontrado")
    desliga_e_confere_disco(vm)


@test
def poweroff_e_disco_consistente(vm: PeachVM) -> None:
    """O que o PeachOS grava é lido pelo Linux e passa no fsck."""
    vm.run("mkdir SALVO")
    vm.run("echo persistiu > SALVO/dado.txt")
    desliga_e_confere_disco(vm)
    env = {"MTOOLS_SKIP_CHECK": "1", "PATH": "/usr/bin:/bin"}
    mtype = subprocess.run(["mtype", "-i", str(vm.image), "::/SALVO/dado.txt"],
                           capture_output=True, text=True, env=env)
    expect(mtype.stdout == "persistiu\n", "mtype leu outro conteúdo", mtype.stdout + mtype.stderr)


# ---------------------------------------------------------------------------

def main() -> int:
    parser = argparse.ArgumentParser(description="Testes de integração do PeachOS")
    parser.add_argument("--image", type=Path, default=Path("build/os.img"))
    parser.add_argument("-k", dest="filter", default="", help="roda só testes com este texto no nome")
    args = parser.parse_args()

    if not args.image.exists():
        print(f"imagem {args.image} não encontrada; rode ./peach build", file=sys.stderr)
        return 2

    selected = [t for t in TESTS if args.filter in t.__name__]
    print(f"Testes de integração (QEMU, {len(selected)} testes):")
    failures = 0
    for fn in selected:
        began = time.monotonic()
        disks = {i: args.image.parent / d if isinstance(d, str) else d for i, d in fn.disks.items()}
        host_port = {guest: free_udp_port() for guest in fn.udp_forward}
        vm = PeachVM(args.image, extra_args=fn.qemu_args, disks=disks, net=fn.net, capture=fn.capture,
                     hostfwd=[f"udp:127.0.0.1:{host}-:{guest}" for guest, host in host_port.items()])
        vm.host_port = host_port
        try:
            vm.boot()
            fn(vm)
            status = "ok"
        except Exception as exc:   # noqa: BLE001 — qualquer erro reprova o teste
            failures += 1
            status = "FALHOU"
            detail = str(exc) if isinstance(exc, VMError) else traceback.format_exc()
        finally:
            vm.close()
        print(f"  {fn.__name__:<32} {status} ({time.monotonic() - began:.1f}s)")
        if status != "ok":
            print("    " + detail.replace("\n", "\n    "))

    print(f"  {len(selected) - failures} de {len(selected)} passaram")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
