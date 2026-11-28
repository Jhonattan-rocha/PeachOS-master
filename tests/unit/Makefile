# =============================================================================
# Testes unitários — rodam no HOST (Linux), em 32 bits como o PeachOS, com
# AddressSanitizer e UndefinedBehaviorSanitizer.
#
#   ./peach test-unit          (ou: make -C tests/unit run, dentro do container)
#
# Cada test_X.c vira um executável ligado só ao código do kernel que ele
# testa, mais stubs (heap do kernel sobre uma área estática, disco em memória).
# =============================================================================

ROOT   := ../..
BUILD  := $(ROOT)/build/unit
CC     := gcc

CFLAGS := -m32 -std=gnu11 -g -O1 -fno-omit-frame-pointer \
          -fsanitize=address,undefined -fno-sanitize-recover=all \
          -Wall -Wextra -Werror -Wno-unused-parameter -Wno-missing-field-initializers \
          -DPEACHOS_HOST_TEST -include $(ROOT)/tests/unit/host_prefix.h \
          -I$(ROOT)/src -I$(ROOT)/include -I$(ROOT)
LDFLAGS := -m32 -fsanitize=address,undefined

LIB     := $(ROOT)/lib/string.c $(ROOT)/lib/printf.c $(ROOT)/lib/strerror.c $(ROOT)/lib/convert.c
STUBS   := stubs.c $(ROOT)/src/memory/heap/heap.c

SRC_heap    := $(ROOT)/src/memory/heap/heap.c $(LIB)
SRC_string  := $(LIB)
SRC_printf  := $(LIB)
SRC_pparser := $(ROOT)/src/fs/pparser.c $(STUBS) $(LIB)
SRC_elf     := $(ROOT)/src/loader/formats/elfloader.c $(STUBS) $(LIB)
SRC_fat16   := $(ROOT)/src/fs/fat/fat16.c $(ROOT)/src/fs/file.c $(ROOT)/src/fs/pparser.c \
               disk_mock.c $(STUBS) $(LIB)
SRC_malloc  := $(ROOT)/programs/stdlib/src/stdlib/malloc.c $(LIB)
SRC_terminal := $(ROOT)/src/video/terminal.c $(LIB)

# O malloc da libpeach tem os mesmos nomes da libc do Linux: renomeia.
EXTRA_malloc := -I$(ROOT)/programs/stdlib/src \
                -Dmalloc=pl_malloc -Dfree=pl_free -Drealloc=pl_realloc -Dcalloc=pl_calloc \
                -Dsbrk=pl_sbrk -Dexit=pl_exit -Dprint=pl_print -Dabort=pl_abort

TESTS := heap string printf pparser elf fat16 malloc terminal
BINS  := $(addprefix $(BUILD)/test_,$(TESTS))

.PHONY: all run clean
all: $(BINS)

define TEST_RULE
$(BUILD)/test_$(1): test_$(1).c $$(SRC_$(1)) test.h stubs.h host_prefix.h
	@mkdir -p $$(@D)
	@printf '  %-7s %s\n' HOSTCC test_$(1)
	@$$(CC) $$(CFLAGS) $$(EXTRA_$(1)) -o $$@ test_$(1).c $$(SRC_$(1)) $$(LDFLAGS)
endef
$(foreach t,$(TESTS),$(eval $(call TEST_RULE,$(t))))

run: $(BINS)
	@echo "Testes unitários (host, ASan + UBSan):"
	@fail=0; for t in $(BINS); do $$t || fail=1; done; exit $$fail

clean:
	rm -rf $(BUILD)
