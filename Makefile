# =============================================================================
# PeachOS — sistema de build
# -----------------------------------------------------------------------------
# Este Makefile roda DENTRO do container Docker (use ./peach na raiz).
#
#   make              kernel + programas + imagem de disco (build/os.img)
#   make kernel       build/kernel.elf (com símbolos) e build/kernel.bin
#   make programs     programas de usuário (build/programs/*.elf)
#   make packages     um pacote por programa + o base (build/pkgs/*.pkg)
#   make image        build/os.img (a raiz é montada instalando os pacotes)
#   make run          QEMU com a tela VGA desenhada no terminal (curses)
#   make run-serial   QEMU só com o console serial (-nographic)
#   make run-vnc      QEMU com servidor VNC em :0 (porta 5900)
#   make debug        QEMU parado esperando o GDB + GDB conectado
#   make test         testes unitários + testes de integração
#   make clean
#
# Variáveis úteis:
#   OPT=-O0   desliga a otimização (padrão: -O2)
#   V=1       mostra os comandos completos
# =============================================================================

CROSS   ?= i686-elf-
CC      := $(CROSS)gcc
AR      := $(CROSS)ar
OBJCOPY := $(CROSS)objcopy
AS      := nasm
PYTHON  ?= python3
QEMU    ?= qemu-system-i386
GDB     ?= gdb

BUILD   := build
OPT     ?= -O2

ifeq ($(V),1)
  Q :=
  say = @true
else
  Q := @
  say = @printf '  %-7s %s\n' $(1) $(2)
endif

# -----------------------------------------------------------------------------
# Flags
# -----------------------------------------------------------------------------
# -ffreestanding/-nostdlib: não existe libc no kernel.
# -fno-pie/-fno-pic:        código em endereço fixo.
# -fno-stack-protector:     não há __stack_chk_fail.
# -fno-omit-frame-pointer:  backtraces legíveis no GDB.
# -fno-tree-loop-distribute-patterns: impede o GCC de trocar o laço de
#                           memset/memcpy por uma chamada a... memset/memcpy.
WARNINGS ?= -Wall -Wextra -Werror -Wno-unused-parameter \
            -Wstrict-prototypes -Wmissing-prototypes -Wshadow \
            -Wpointer-arith -Wwrite-strings -Wvla

COMMON_CFLAGS := -std=gnu11 -m32 -march=i686 -g $(OPT) \
                 -ffreestanding -fno-builtin -nostdlib \
                 -fno-pie -fno-pic -fno-stack-protector \
                 -fno-omit-frame-pointer -fno-tree-loop-distribute-patterns \
                 -fno-asynchronous-unwind-tables \
                 $(WARNINGS) -MMD -MP

# include/ = ABI compartilhada (peachos/*.h); . = lib/ compartilhada
# -mgeneral-regs-only: o kernel nunca toca nos registradores x87/SSE. É o que
# permite trocar o estado da FPU só quando muda o dono (src/cpu/fpu.h): se o
# kernel usasse um xmm, estragaria a conta de um programa no meio.
KERNEL_CFLAGS := $(COMMON_CFLAGS) -mgeneral-regs-only -Isrc -Iinclude -I. -D__PEACHOS_KERNEL__
USER_CFLAGS   := $(COMMON_CFLAGS) -Iprograms/stdlib/src -Iinclude -I.
ASFLAGS       := -f elf32 -g -F dwarf
LDFLAGS       := -nostdlib -ffreestanding -Wl,--no-warn-rwx-segments

# -----------------------------------------------------------------------------
# Kernel
# -----------------------------------------------------------------------------
# lib/ tem código C sem dependências, compilado no kernel E na libpeach.
SHARED_C   := $(sort $(shell find lib -name '*.c'))

KERNEL_C   := $(sort $(shell find src -name '*.c'))
KERNEL_ASM := $(sort $(shell find src -name '*.asm' ! -path 'src/boot/*'))
KERNEL_OBJ := $(patsubst src/%.c,$(BUILD)/kernel/%.o,$(KERNEL_C)) \
              $(patsubst src/%.asm,$(BUILD)/kernel/%.asm.o,$(KERNEL_ASM)) \
              $(patsubst lib/%.c,$(BUILD)/kernel/lib/%.o,$(SHARED_C))

KERNEL_ELF := $(BUILD)/kernel.elf
KERNEL_BIN := $(BUILD)/kernel.bin
BOOT_BIN   := $(BUILD)/boot.bin
OS_IMG     := $(BUILD)/os.img
DISK1_IMG  := $(BUILD)/disk1.img

# -----------------------------------------------------------------------------
# Userland: biblioteca padrão (libpeach) + programas
# -----------------------------------------------------------------------------
LIBC_SRC   := programs/stdlib/src
LIBC_C     := $(sort $(shell find $(LIBC_SRC) -name '*.c'))
LIBC_ASM   := $(sort $(shell find $(LIBC_SRC) -name '*.asm' ! -name 'start.asm'))
LIBC_OBJ   := $(patsubst programs/%.c,$(BUILD)/programs/%.o,$(LIBC_C)) \
              $(patsubst programs/%.asm,$(BUILD)/programs/%.asm.o,$(LIBC_ASM)) \
              $(patsubst lib/%.c,$(BUILD)/programs/lib/%.o,$(SHARED_C))
LIBC       := $(BUILD)/programs/libpeach.a
CRT0       := $(BUILD)/programs/stdlib/src/start.asm.o
USER_LD    := programs/user.ld

# Todo diretório em programs/ (exceto stdlib) é um programa: programs/NOME/**.c
# (subpastas host/ guardam código só para o Linux e ficam de fora)
PROGRAMS     := $(sort $(filter-out stdlib,$(notdir $(patsubst %/,%,$(wildcard programs/*/)))))
PROGRAM_ELFS := $(foreach p,$(PROGRAMS),$(BUILD)/programs/$(p).elf)
# Cópias sem informação de debug vão para o disco; as completas ficam para o GDB.
PROGRAM_BINS := $(foreach p,$(PROGRAMS),$(BUILD)/strip/$(p).elf)
STRIP   := $(CROSS)strip

DEPS := $(shell find $(BUILD) -name '*.d' 2>/dev/null)

# -----------------------------------------------------------------------------
# Alvos principais
# -----------------------------------------------------------------------------
.PHONY: all kernel programs packages image clean run run-serial run-vnc debug \
        test test-unit test-integration
.DEFAULT_GOAL := all

all: image

kernel: $(KERNEL_BIN)

programs: $(PROGRAM_ELFS)

image: $(OS_IMG) $(DISK1_IMG)

# -----------------------------------------------------------------------------
# Pacotes, o repositório e a raiz do disco (decisões D5, D9 e D11)
# -----------------------------------------------------------------------------
# Cada programa vira um pacote a partir da receita programs/NOME/package.info
# (mais os arquivos de programs/NOME/files/, se houver); cada pasta de
# packages/ é um pacote sem código (o base, dados...).
#
# Todos vão para o repositório (build/repo → 1:/REPO). Só os de IMAGE_SET vêm
# instalados no disco 0: a raiz é montada pelo PRÓPRIO pkg, compilado para o
# Linux e rodando com --root, então o que vai para a imagem é exatamente o
# que o pkg do PeachOS gravaria. O resto se instala com `pkg install NOME`.
IMAGE_SET    := base shell pkg hello blank crash selftest udp

HOSTCC       ?= gcc
HOST_PKG     := $(BUILD)/host/pkg
HOST_PKG_SRC := programs/pkg/pkg.c $(sort $(wildcard programs/pkg/lib/*.c)) \
                programs/pkg/host/os_posix.c

PKG_OUT       := $(BUILD)/pkgs
PROGRAM_PKGS  := $(foreach p,$(PROGRAMS),$(PKG_OUT)/$(p).pkg)
DATA_PACKAGES := $(sort $(notdir $(patsubst %/,%,$(wildcard packages/*/))))
DATA_PKGS     := $(foreach p,$(DATA_PACKAGES),$(PKG_OUT)/$(p).pkg)
ALL_PKGS      := $(DATA_PKGS) $(PROGRAM_PKGS)
IMAGE_PKGS    := $(foreach p,$(IMAGE_SET),$(PKG_OUT)/$(p).pkg)

REPO_DIR     := $(BUILD)/repo
REPO_STAMP   := $(BUILD)/repo.stamp
ROOT_DIR     := $(BUILD)/root
ROOT_STAMP   := $(BUILD)/root.stamp

$(HOST_PKG): $(HOST_PKG_SRC) $(wildcard programs/pkg/lib/*.h)
	$(call say,HOSTCC,$@)
	$(Q)mkdir -p $(@D)
	$(Q)$(HOSTCC) -std=gnu11 -O2 $(WARNINGS) -DPEACHOS_HOST -Iinclude -o $@ $(HOST_PKG_SRC)

# Sem isto o make apagaria build/strip/*.elf ao terminar: eles só aparecem
# no meio de uma cadeia de regras de padrão e contariam como intermediários.
.SECONDARY: $(PROGRAM_BINS)

$(PKG_OUT)/%.pkg: $(BUILD)/strip/%.elf programs/%/package.info tools/mkpkg.py
	$(call say,MKPKG,$@)
	$(Q)$(PYTHON) tools/mkpkg.py --info programs/$*/package.info --file BIN/$*.elf=$< -o $@

# Os arquivos extras de cada programa (programs/NOME/files/) e de cada pacote
# de packages/ também são dependências do pacote.
$(foreach p,$(PROGRAMS),$(eval $(PKG_OUT)/$(p).pkg: $(shell find programs/$(p)/files -type f 2>/dev/null)))

define DATA_PKG_RULES
$(PKG_OUT)/$(1).pkg: $$(shell find packages/$(1) -type f) tools/mkpkg.py
	$$(call say,MKPKG,$$@)
	$$(Q)$$(PYTHON) tools/mkpkg.py --info packages/$(1)/package.info -o $$@
endef
$(foreach p,$(DATA_PACKAGES),$(eval $(call DATA_PKG_RULES,$(p))))

$(REPO_STAMP): $(ALL_PKGS) tools/mkrepo.py
	$(call say,MKREPO,$(REPO_DIR))
	$(Q)$(PYTHON) tools/mkrepo.py --name base --output $(REPO_DIR) $(ALL_PKGS)
	$(Q)touch $@

$(ROOT_STAMP): $(HOST_PKG) $(IMAGE_PKGS) tools/mkroot.py
	$(call say,MKROOT,$(ROOT_DIR))
	$(Q)$(PYTHON) tools/mkroot.py --pkg $(HOST_PKG) --root $(ROOT_DIR) $(IMAGE_PKGS)
	$(Q)touch $@

packages: $(ALL_PKGS)

$(OS_IMG): $(BOOT_BIN) $(KERNEL_BIN) $(ROOT_STAMP) tools/mkimage.py
	$(call say,IMAGE,$@)
	$(Q)$(PYTHON) tools/mkimage.py --boot $(BOOT_BIN) --kernel $(KERNEL_BIN) \
	    --tree $(ROOT_DIR) --output $@

# O segundo disco (1:/, primário escravo) é o repositório: 1:/REPO, a origem
# do [base] em ETC/PKG/REPOS.
$(DISK1_IMG): $(REPO_STAMP) tools/mkimage.py
	$(call say,IMAGE,$@)
	$(Q)$(PYTHON) tools/mkimage.py --label DADOS --size 16 --volume-id D1050001 \
	    --tree REPO=$(REPO_DIR) --output $@

$(BUILD)/strip/%.elf: $(BUILD)/programs/%.elf
	$(call say,STRIP,$@)
	$(Q)mkdir -p $(@D)
	$(Q)$(STRIP) --strip-debug -o $@ $<

# -----------------------------------------------------------------------------
# Regras de compilação
# -----------------------------------------------------------------------------
$(BOOT_BIN): src/boot/boot.asm
	$(call say,NASM,$<)
	$(Q)mkdir -p $(@D)
	$(Q)$(AS) -f bin $< -o $@

$(KERNEL_ELF): $(KERNEL_OBJ) src/linker.ld
	$(call say,LD,$@)
	$(Q)$(CC) $(LDFLAGS) -T src/linker.ld -o $@ $(KERNEL_OBJ) -lgcc

$(KERNEL_BIN): $(KERNEL_ELF)
	$(call say,OBJCOPY,$@)
	$(Q)$(OBJCOPY) -O binary $< $@

$(BUILD)/kernel/%.o: src/%.c
	$(call say,CC,$<)
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) $(KERNEL_CFLAGS) -c $< -o $@

$(BUILD)/kernel/%.asm.o: src/%.asm
	$(call say,NASM,$<)
	$(Q)mkdir -p $(@D)
	$(Q)$(AS) $(ASFLAGS) $< -o $@

$(BUILD)/kernel/lib/%.o: lib/%.c
	$(call say,CC,$<)
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) $(KERNEL_CFLAGS) -c $< -o $@

$(BUILD)/programs/lib/%.o: lib/%.c
	$(call say,CC,$<)
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) $(USER_CFLAGS) -c $< -o $@

$(BUILD)/programs/%.o: programs/%.c
	$(call say,CC,$<)
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) $(USER_CFLAGS) -c $< -o $@

$(BUILD)/programs/%.asm.o: programs/%.asm
	$(call say,NASM,$<)
	$(Q)mkdir -p $(@D)
	$(Q)$(AS) $(ASFLAGS) $< -o $@

$(LIBC): $(LIBC_OBJ)
	$(call say,AR,$@)
	$(Q)rm -f $@
	$(Q)$(AR) rcs $@ $^

# Um bloco de regras por programa (programs/NOME → build/programs/NOME.elf)
define PROGRAM_RULES
$(1)_OBJ := $$(patsubst programs/%.c,$(BUILD)/programs/%.o,$$(sort $$(shell find programs/$(1) -name '*.c' ! -path '*/host/*')))
$(BUILD)/programs/$(1).elf: $$($(1)_OBJ) $(CRT0) $(LIBC) $(USER_LD)
	$$(call say,LD,$$@)
	$$(Q)$$(CC) $$(LDFLAGS) -T $(USER_LD) -o $$@ $(CRT0) $$($(1)_OBJ) $(LIBC) -lgcc
endef
$(foreach p,$(PROGRAMS),$(eval $(call PROGRAM_RULES,$(p))))

# -----------------------------------------------------------------------------
# Execução
# -----------------------------------------------------------------------------
# isa-debug-exit: o kernel pode encerrar o QEMU com um código (usado em panic
# e nos testes). -no-reboot: um triple fault encerra em vez de reiniciar.
# QEMU_EXTRA: flags adicionais, ex.: QEMU_EXTRA="-d int,cpu_reset -D build/qemu.log"
QEMU_EXTRA ?=
# Rede: um e1000 com a rede "user" do QEMU (NAT, DHCP em 10.0.2.2).
# PCAP=build/rede.pcap grava todo o tráfego da placa (abre no Wireshark).
PCAP ?=
QEMU_NET   := -netdev user,id=rede -device e1000,netdev=rede \
              $(if $(PCAP),-object filter-dump,id=captura,netdev=rede,file=$(PCAP))
QEMU_FLAGS := -m 128M -drive file=$(OS_IMG),format=raw,if=ide,index=0 \
              -drive file=$(DISK1_IMG),format=raw,if=ide,index=1 $(QEMU_NET) \
              -device isa-debug-exit,iobase=0xf4,iosize=0x04 -no-reboot $(QEMU_EXTRA)

run: $(OS_IMG) $(DISK1_IMG)
	$(QEMU) $(QEMU_FLAGS) -display curses -serial file:$(BUILD)/serial.log

run-serial: $(OS_IMG) $(DISK1_IMG)
	$(QEMU) $(QEMU_FLAGS) -nographic

run-vnc: $(OS_IMG) $(DISK1_IMG)
	@echo "VNC em localhost:5900 (Ctrl+C aqui encerra)"
	$(QEMU) $(QEMU_FLAGS) -display none -vnc 0.0.0.0:0 -serial stdio

# A tela fica num VNC (localhost:5900) para você usar o sistema enquanto o
# GDB ocupa o terminal.
debug: $(OS_IMG) $(DISK1_IMG)
	@echo "Tela do PeachOS: conecte um cliente VNC em localhost:5900"
	$(QEMU) $(QEMU_FLAGS) -display none -vnc 0.0.0.0:0 -serial file:$(BUILD)/serial.log -s -S & \
	$(GDB) -q -x tools/gdbinit $(KERNEL_ELF); kill %1 2>/dev/null || true

# -----------------------------------------------------------------------------
# Testes
# -----------------------------------------------------------------------------
test: test-unit test-integration

test-unit:
	$(Q)$(MAKE) --no-print-directory -C tests/unit run

test-integration: $(OS_IMG) $(DISK1_IMG)
	$(Q)$(PYTHON) tests/integration/run.py --image $(OS_IMG)

clean:
	$(call say,RM,$(BUILD))
	$(Q)rm -rf $(BUILD)
	$(Q)$(MAKE) --no-print-directory -C tests/unit clean 2>/dev/null || true

-include $(DEPS)
