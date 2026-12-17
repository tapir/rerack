# Eventide H3500 native library and firmware reverse-engineering workspace. Run from the
# project root.
#
#   make build                          the static library, build/default/libh35k.a (the default)
#   make install                        libh35k.a, the headers and h35k.pc under PREFIX (/usr/local),
#                                       DESTDIR-aware
#   make uninstall                      remove what make install installed
#   make check-install                  build a C and a C++ host against a staged install
#   make check                          every fixture and the align calls, offline
#   make check-fixture FIXTURE=<name>   one fixture, or several names in quotes
#   make benchmark-all-fx               every effect's processing time in ns per frame
#   make benchmark-fx FX=<name>         one effect, or several names in quotes
#   make check-convert                  every conversion path; NEON and RVV under qemu
#   make harness                        build the co-simulation, build/harness/libh35k_cosim.a
#   make check-firmware-trace           smoke-test captures with unmodified firmware
#   make record-all-fixtures            rewrite tests/fixtures/ from the emulator
#   make record-fixture FIXTURE=<name>  rewrite one fixture (tms32010: the DSP arithmetic)
#   make export-presets                 write build/factory_presets.json, the factory programs
#                                       as the ReRack plugin's effects and knob values
#   make windows                        rewrite tests/h35k_windows.h, each knob's window in the
#                                       firmware's own descriptor, from the ROM splits
#   make check-windows                  re-derive that table and fail on drift
#   make firmware                       download Eventide's firmware set, the user's manual and the H3000
#                                       service manual into reverse_engineering/downloads/, extract the chips
#                                       and split the ROMs under reverse_engineering/firmware/
#   make ghidra-prepare                 firmware, then disassemble every record and build the Ghidra
#                                       project (see reverse_engineering/README.md)
#   make ghidra-clean                   remove what ghidra-prepare generates, but not the downloads
#                                       or the Ghidra project and its exports
#   make format                         apply clang-format
#   make static-check                   format check, cppcheck, clang and gcc warnings and analyzers
#   make sanitize                       every check and the quick converter test under ASan and
#                                       UBSan, with gcc and clang
#   make coverage                       gcov line and branch coverage of src/
#   make clean                          remove every build artifact
#
# The library builds into build/, as do the test programs and every generated file.

CC ?= cc
CXX ?= c++
CFLAGS ?= -O2 -g
GCC ?= gcc
CLANG ?= clang
CLANG_FORMAT ?= clang-format
CPPCHECK ?= cppcheck
AARCH64_CC ?= aarch64-linux-gnu-gcc
QEMU_AARCH64 ?= qemu-aarch64
AARCH64_SYSROOT ?= /usr/aarch64-linux-gnu
RISCV64_CC ?= riscv64-linux-gnu-gcc
QEMU_RISCV64 ?= qemu-riscv64
RISCV64_SYSROOT ?= /usr/riscv64-linux-gnu
# The analyzers and firmware recorders can use substantial memory per worker.
JOBS ?= 2
PYTHON ?= python3
GHIDRA ?= /opt/ghidra
PYGHIDRA ?= $(HOME)/.local/share/gmajor2/pyghidra/bin/python
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr/local
LIBDIR ?= $(PREFIX)/lib
INCLUDEDIR ?= $(PREFIX)/include
VERSION := 0.1.0
RE := reverse_engineering
FIRMWARE := $(RE)/firmware
GHIDRA_PROJECT := $(RE)/ghidra/H3500.gpr

BUILD ?= build/default
HARNESS_LIB := build/harness/libh35k_cosim.a

STRICT := -std=c17 -Wall -Wextra -Werror -Wpedantic -Wformat=2 -Wshadow -Wundef \
          -Wcast-qual -Wpointer-arith -Wwrite-strings -Wstrict-prototypes \
          -Wold-style-definition -Wmissing-prototypes -Wredundant-decls \
          -Wdouble-promotion -Wvla -Wswitch-enum -Wconversion -Wsign-conversion
DEPFLAGS := -MMD -MP
C_DIRS := src tests
INCLUDES := $(addprefix -I,$(C_DIRS)) -I$(RE)/harness

MACHINE := $(shell $(CC) -dumpmachine)
ARCH := $(if $(findstring x86_64,$(MACHINE)),x86_64,$(if $(findstring aarch64,$(MACHINE)),aarch64,))

LIB_OBJECTS := $(patsubst %.c,$(BUILD)/%.o,$(wildcard src/*.c))
LIB_HEADERS := $(filter-out src/h35k_process.h src/%_kernel.h src/rr_value.h, \
                 $(wildcard src/*.h))
# Plugins are shared objects: the library has to be position-independent, and hiding its
# symbols keeps two plugins that embed different versions from binding to each other's.
$(LIB_OBJECTS): LIB_FLAGS := -fPIC -fvisibility=hidden
SHARED_OBJECTS := $(patsubst %.c,$(BUILD)/%.o,tests/h35k_fixture.c tests/h35k_signal.c \
                   $(wildcard tests/effect_*.c))
CHECK_OBJECTS := $(BUILD)/tests/h35k_check.o $(BUILD)/tests/h35k_tms32010_check.o \
                 $(SHARED_OBJECTS)
TMS_RECORD := $(BUILD)/h35k_tms32010_record
MAME_TMS := $(RE)/third_party/mame/src/devices/cpu/tms320c1x
TMS_OBJECTS := $(addprefix build/harness/obj/,tms320c1x.o tms320c1x_dasm.o)
FIRMWARE_OBJECTS := $(BUILD)/tests/h35k_firmware.o \
                    $(patsubst %.c,$(BUILD)/%.o,$(wildcard tests/firmware_*.c)) $(SHARED_OBJECTS)
RECORD_OBJECTS := $(BUILD)/tests/h35k_record.o $(FIRMWARE_OBJECTS)
PRESETS_OBJECTS := $(BUILD)/tests/h35k_presets_dump.o $(FIRMWARE_OBJECTS)
BENCH_OBJECTS := $(BUILD)/tests/h35k_bench.o $(SHARED_OBJECTS)
LIVE_TESTS := h35k_diatonicshift_live h35k_dualshift_replay h35k_fixed_rate_live h35k_modfactory_live \
              h35k_multishift_live h35k_patchfactory_live h35k_patchfactory_splice \
              h35k_reverseshift_live h35k_shift_live h35k_tracker_live h35k_vocoder_live
OBJECTS := $(sort $(LIB_OBJECTS) $(CHECK_OBJECTS) $(RECORD_OBJECTS) $(PRESETS_OBJECTS) \
                  $(BENCH_OBJECTS) $(addprefix $(BUILD)/tests/,$(addsuffix .o,$(LIVE_TESTS))) \
                  $(BUILD)/tests/h35k_align_check.o)
DEPS := $(OBJECTS:.o=.d)

C_FILES := $(foreach dir,$(C_DIRS),$(wildcard $(dir)/*.c))
# tests/h35k_windows.h is generated in the shape the generator writes, so it stays out of the
# formatter.
FORMAT_FILES := $(filter-out tests/h35k_windows.h,\
                  $(C_FILES) $(foreach dir,$(C_DIRS),$(wildcard $(dir)/*.h)) $(wildcard tests/*.cpp))

# h35k_convert.c picks its path when it is compiled, so every path gets its own test binary.
CONVERT_VARIANTS := scalar
CONVERT_FLAGS_scalar := -DH35K_NO_SIMD
CONVERT_NEEDS_scalar :=
CONVERT_NAMES_scalar := scalar
ifeq ($(ARCH),x86_64)
CONVERT_VARIANTS += sse2 avx2 avx512
CONVERT_FLAGS_sse2 := -march=x86-64
CONVERT_FLAGS_avx2 := -march=x86-64-v3
CONVERT_FLAGS_avx512 := -march=x86-64-v4
CONVERT_NEEDS_sse2 := sse2
CONVERT_NEEDS_avx2 := avx2
CONVERT_NEEDS_avx512 := avx512f
CONVERT_NAMES_sse2 := SSE2
CONVERT_NAMES_avx2 := AVX2
CONVERT_NAMES_avx512 := AVX-512
else ifeq ($(ARCH),aarch64)
CONVERT_VARIANTS += neon
CONVERT_FLAGS_neon :=
CONVERT_NEEDS_neon :=
CONVERT_NAMES_neon := NEON
endif
CONVERT_BINS := $(foreach v,$(CONVERT_VARIANTS),$(BUILD)/test_convert_$(v))

# $(call convert,<path>,<arguments>)
convert = if [ -n '$(CONVERT_NEEDS_$1)' ] && ! grep -qw '$(CONVERT_NEEDS_$1)' /proc/cpuinfo; then \
            printf 'convert         SKIP  %s: not on this CPU\n' '$(CONVERT_NAMES_$1)'; \
          else $(BUILD)/test_convert_$1 --expect '$(CONVERT_NAMES_$1)' $2; fi

CONVERT_NATIVE := $(addprefix check-convert-,$(CONVERT_VARIANTS))
CONVERT_TARGETS := $(CONVERT_NATIVE)
ifeq ($(ARCH),x86_64)
CONVERT_TARGETS += check-convert-neon check-convert-rvv
endif

# The RVV path runs at 128- and 1024-bit vectors, and built for Zve32f, the smallest vector
# extension it accepts.
RVV_ARCH := rv64gcv
RVV_ARCH_ZVE32F := rv64imafdc_zve32f
RVV_CPU = rv64,v=true,vlen=$1
RVV_CPU_ZVE32F := rv64,v=false,zve32f=true,vlen=128

.DEFAULT_GOAL := build
.DELETE_ON_ERROR:

build: $(BUILD)/libh35k.a

install: $(BUILD)/libh35k.a
	install -d $(DESTDIR)$(LIBDIR)/pkgconfig $(DESTDIR)$(INCLUDEDIR)/h35k
	install -m 644 $(BUILD)/libh35k.a $(DESTDIR)$(LIBDIR)/libh35k.a
	install -m 644 $(LIB_HEADERS) $(DESTDIR)$(INCLUDEDIR)/h35k/
	printf '%s\n' 'prefix=$(PREFIX)' 'libdir=$(LIBDIR)' 'includedir=$(INCLUDEDIR)' '' \
	  'Name: h35k' 'Description: Native Eventide H3500 effects' \
	  'Version: $(VERSION)' 'Cflags: -I$${includedir}/h35k' 'Libs: -L$${libdir} -lh35k -lm' \
	  > $(DESTDIR)$(LIBDIR)/pkgconfig/h35k.pc

uninstall:
	rm -f $(DESTDIR)$(LIBDIR)/libh35k.a $(DESTDIR)$(LIBDIR)/pkgconfig/h35k.pc
	rm -rf $(DESTDIR)$(INCLUDEDIR)/h35k

INSTALL_CHECK := build/install-check
CXX_STRICT := -std=c++17 -Wall -Wextra -Werror -Wpedantic -Wshadow -Wconversion -Wsign-conversion

check-install: $(BUILD)/libh35k.a
	@rm -rf $(INSTALL_CHECK)
	@$(MAKE) --no-print-directory install PREFIX=$(CURDIR)/$(INSTALL_CHECK) >/dev/null
	@for header in $(notdir $(wildcard src/h35k_*_setup.h)); do \
	  grep -q "#include \"$$header\"" src/h35k.h || \
	    { echo "check-install: h35k.h does not include $$header" >&2; exit 1; }; \
	done
	@export PKG_CONFIG_PATH=$(CURDIR)/$(INSTALL_CHECK)/lib/pkgconfig && \
	  $(CC) $(STRICT) $(CFLAGS) $$($(PKG_CONFIG) --cflags h35k) -o $(INSTALL_CHECK)/host_c \
	    tests/test_install.c $$($(PKG_CONFIG) --libs h35k) && \
	  $(CXX) $(CXX_STRICT) $(CFLAGS) $$($(PKG_CONFIG) --cflags h35k) -o $(INSTALL_CHECK)/host_cxx \
	    -x c++ tests/test_install.c -x none $$($(PKG_CONFIG) --libs h35k) && \
	  $(INSTALL_CHECK)/host_c && $(INSTALL_CHECK)/host_cxx

check: $(BUILD)/h35k_check $(BUILD)/h35k_align_check
	@$(BUILD)/h35k_check
	@$(BUILD)/h35k_align_check

check-fixture: $(BUILD)/h35k_check
	@if [ -z "$(FIXTURE)" ]; then echo 'usage: make check-fixture FIXTURE=<name>' >&2; exit 1; fi
	@$(BUILD)/h35k_check $(FIXTURE)

benchmark-all-fx: $(BUILD)/h35k_bench
	@$(BUILD)/h35k_bench

benchmark-fx: $(BUILD)/h35k_bench
	@if [ -z "$(FX)" ]; then echo 'usage: make benchmark-fx FX=<name>' >&2; exit 1; fi
	@$(BUILD)/h35k_bench $(FX)

check-convert: $(CONVERT_TARGETS)

$(CONVERT_NATIVE): check-convert-%: $(BUILD)/test_convert_%
	@$(call convert,$*,--exhaustive)

ifeq ($(ARCH),x86_64)
check-convert-neon:
	@mkdir -p $(BUILD)
	@if command -v $(AARCH64_CC) >/dev/null 2>&1 && command -v $(QEMU_AARCH64) >/dev/null 2>&1; then \
	  $(AARCH64_CC) $(STRICT) $(CFLAGS) -static $(INCLUDES) -o $(BUILD)/test_convert_neon_aarch64 \
	    tests/test_convert.c src/h35k_convert.c -lm && \
	  $(QEMU_AARCH64) $(BUILD)/test_convert_neon_aarch64 --expect NEON --exhaustive; \
	else \
	  printf 'convert         SKIP  NEON: no %s or %s\n' '$(AARCH64_CC)' '$(QEMU_AARCH64)'; \
	fi

check-convert-rvv:
	@mkdir -p $(BUILD)
	@if command -v $(RISCV64_CC) >/dev/null 2>&1 && command -v $(QEMU_RISCV64) >/dev/null 2>&1; then \
	  $(RISCV64_CC) $(STRICT) $(CFLAGS) -march=$(RVV_ARCH) -static $(INCLUDES) \
	    -o $(BUILD)/test_convert_rvv_riscv64 tests/test_convert.c src/h35k_convert.c -lm && \
	  $(RISCV64_CC) $(STRICT) $(CFLAGS) -march=$(RVV_ARCH_ZVE32F) -static $(INCLUDES) \
	    -o $(BUILD)/test_convert_zve32f_riscv64 tests/test_convert.c src/h35k_convert.c -lm && \
	  $(QEMU_RISCV64) -cpu $(call RVV_CPU,128) $(BUILD)/test_convert_rvv_riscv64 \
	    --expect RVV --exhaustive && \
	  $(QEMU_RISCV64) -cpu $(call RVV_CPU,1024) $(BUILD)/test_convert_rvv_riscv64 --expect RVV && \
	  $(QEMU_RISCV64) -cpu $(RVV_CPU_ZVE32F) $(BUILD)/test_convert_zve32f_riscv64 --expect RVV; \
	else \
	  printf 'convert         SKIP  RVV: no %s or %s\n' '$(RISCV64_CC)' '$(QEMU_RISCV64)'; \
	fi
endif

firmware:
	@$(PYTHON) $(RE)/prepare_firmware.py

dasm-tools:
	@$(MAKE) -C $(RE)/tools

# The Ghidra project is built once: it may hold the user's own analysis.
ghidra-prepare: firmware dasm-tools
	@$(PYTHON) $(RE)/build_workspace.py --firmware $(FIRMWARE) --output $(RE)
	@if [ -e $(GHIDRA_PROJECT) ]; then \
	  echo '$(GHIDRA_PROJECT) exists and is kept'; \
	elif [ -d $(GHIDRA) ] && $(PYGHIDRA) -c 'import pyghidra' 2>/dev/null; then \
	  $(PYGHIDRA) $(RE)/build_ghidra.py --ghidra $(GHIDRA) --firmware $(FIRMWARE); \
	else \
	  echo 'SKIP the Ghidra project: it needs Ghidra in $(GHIDRA) and PyGhidra in $(PYGHIDRA)'; \
	  echo '     (GHIDRA= and PYGHIDRA= move them; reverse_engineering/README.md installs them)'; \
	fi

# The exports stay with the project: only building the project writes them.
ghidra-clean:
	rm -rf $(FIRMWARE) \
	  $(addprefix $(RE)/,asm callgraph pal memory_map.csv entrypoints.csv seeds.csv segments.csv)

.PHONY: harness check-firmware-trace
harness:
	@$(MAKE) -C $(RE)/harness BUILD=$(abspath $(dir $(HARNESS_LIB)))

check-firmware-trace: firmware $(addprefix $(BUILD)/,$(LIVE_TESTS))
	@sh $(RE)/harness/check_firmware_trace.sh
	@set -e; for test in $(addprefix $(BUILD)/,$(LIVE_TESTS)); do $$test; done

export-presets: harness firmware $(BUILD)/h35k_presets_dump
	@$(PYTHON) $(RE)/export_presets.py

# The knob windows the firmware's descriptors give, which h35k_check compares every test
# table against. The table is checked in, so `make check` reads it offline; check-windows
# re-derives it from the ROM splits and fails on drift.
windows: firmware
	@$(PYTHON) $(RE)/knob_table.py --emit tests/h35k_windows.h

check-windows: firmware
	@mkdir -p $(BUILD)
	@$(PYTHON) $(RE)/knob_table.py --emit $(BUILD)/h35k_windows.h
	@diff -u tests/h35k_windows.h $(BUILD)/h35k_windows.h

record-all-fixtures: harness firmware $(BUILD)/h35k_record $(TMS_RECORD)
	@mkdir -p tests/fixtures
	@$(TMS_RECORD) tests/fixtures/tms32010.bin >/dev/null
	@$(BUILD)/h35k_record --list | xargs -P $(JOBS) -I{} $(BUILD)/h35k_record {} tests/fixtures/{}.bin

record-fixture: harness firmware $(BUILD)/h35k_record $(TMS_RECORD)
	@if [ -z "$(FIXTURE)" ]; then echo 'usage: make record-fixture FIXTURE=<name>' >&2; exit 1; fi
	@mkdir -p tests/fixtures
	@for name in $(FIXTURE); do \
	  if [ "$$name" = tms32010 ]; then \
	    $(TMS_RECORD) tests/fixtures/tms32010.bin >/dev/null || exit 1; \
	  else \
	    $(BUILD)/h35k_record $$name tests/fixtures/$$name.bin || exit 1; \
	  fi; \
	done

format:
	@$(CLANG_FORMAT) -i $(FORMAT_FILES)

static-check: static-format static-cppcheck static-clang static-gcc

static-format:
	@$(CLANG_FORMAT) --dry-run --Werror $(FORMAT_FILES)

# cppcheck 2.22 has no c17; C17 adds no rule cppcheck models, so c11 is the
# closest standard it accepts.
static-cppcheck:
	@$(CPPCHECK) --enable=warning,style,performance,portability \
	  --inline-suppr --error-exitcode=1 --suppress=missingIncludeSystem \
	  --suppress=knownConditionTrueFalse:tests/h35k_check.c \
	  --suppress=knownConditionTrueFalse:tests/h35k_tms32010_check.c --quiet \
	  --std=c11 $(INCLUDES) $(C_FILES)

# $(call clang_check,<flags>,<file>): clang --analyze silences ordinary warnings, so they get
# their own pass.
clang_check = $(CLANG) $(STRICT) $(INCLUDES) $1 -fsyntax-only $2 && \
              $(CLANG) --analyze -Xclang -analyzer-werror -Xclang -analyzer-output=text \
                -o /dev/null -std=c17 $(INCLUDES) $1 $2

# $(call gcc_check,<compiler>,<flags>,<file>): the flow warnings need -O2; the analyzer sees
# most at -O0, before the optimizer deletes code.
gcc_check = $1 $(STRICT) -O2 $(INCLUDES) $2 -c $3 -o /dev/null && \
            $1 $(STRICT) -O0 -fanalyzer $(INCLUDES) $2 -c $3 -o /dev/null

static-clang:
	@printf '%s\n' $(C_FILES) | xargs -P $(JOBS) -n 1 sh -c '$(call clang_check,,"$$0")'
ifeq ($(ARCH),x86_64)
	@for flags in -DH35K_NO_SIMD -march=x86-64-v3 -march=x86-64-v4; do \
	  $(call clang_check,$$flags,src/h35k_convert.c) || exit 1; \
	done
	@if [ -d $(AARCH64_SYSROOT) ]; then \
	  $(call clang_check,--target=aarch64-linux-gnu --sysroot=$(AARCH64_SYSROOT),src/h35k_convert.c); \
	else \
	  echo 'SKIP static-clang NEON path: no $(AARCH64_SYSROOT)'; \
	fi
	@if [ -d $(RISCV64_SYSROOT) ]; then \
	  for arch in $(RVV_ARCH) $(RVV_ARCH_ZVE32F); do \
	    $(call clang_check,--target=riscv64-linux-gnu -march=$$arch --sysroot=$(RISCV64_SYSROOT),src/h35k_convert.c) || exit 1; \
	  done; \
	else \
	  echo 'SKIP static-clang RVV path: no $(RISCV64_SYSROOT)'; \
	fi
else
	@echo 'SKIP static-clang: the other conversion paths are checked on x86-64 only'
endif
	@echo 'static-clang: $(words $(C_FILES)) files clean'

static-gcc:
	@printf '%s\n' $(C_FILES) | xargs -P $(JOBS) -n 1 sh -c '$(call gcc_check,$(GCC),,"$$0")'
ifeq ($(ARCH),x86_64)
	@for flags in -DH35K_NO_SIMD -march=x86-64-v3 -march=x86-64-v4; do \
	  $(call gcc_check,$(GCC),$$flags,src/h35k_convert.c) || exit 1; \
	done
	@if command -v $(AARCH64_CC) >/dev/null 2>&1; then \
	  $(call gcc_check,$(AARCH64_CC),,src/h35k_convert.c); \
	else \
	  echo 'SKIP static-gcc NEON path: no $(AARCH64_CC)'; \
	fi
	@if command -v $(RISCV64_CC) >/dev/null 2>&1; then \
	  for arch in $(RVV_ARCH) $(RVV_ARCH_ZVE32F); do \
	    $(call gcc_check,$(RISCV64_CC),-march=$$arch,src/h35k_convert.c) || exit 1; \
	  done; \
	else \
	  echo 'SKIP static-gcc RVV path: no $(RISCV64_CC)'; \
	fi
else
	@echo 'SKIP static-gcc: the other conversion paths are checked on x86-64 only'
endif
	@echo 'static-gcc: $(words $(C_FILES)) files clean'

SANITIZE_FLAGS := -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
                  -fno-omit-frame-pointer -DH35K_INSTRUMENTED

sanitize: sanitize-gcc sanitize-clang

sanitize-gcc:
	@$(MAKE) --no-print-directory BUILD=build/sanitize-gcc CC='$(GCC)' \
	  CFLAGS='$(SANITIZE_FLAGS)' exercise

sanitize-clang:
	@$(MAKE) --no-print-directory BUILD=build/sanitize-clang CC='$(CLANG)' \
	  CFLAGS='$(SANITIZE_FLAGS)' exercise

exercise: $(BUILD)/h35k_check $(BUILD)/h35k_align_check $(CONVERT_BINS)
	@$(BUILD)/h35k_check
	@$(BUILD)/h35k_align_check
	@$(foreach v,$(CONVERT_VARIANTS),$(call convert,$(v),) &&) true

# gcov runs inside build/coverage, so the sources are recorded by absolute path.
# Each converter test compiles its own h35k_convert.c, and all of them count.
coverage:
	@rm -rf build/coverage
	@$(MAKE) --no-print-directory BUILD=build/coverage \
	  CFLAGS='-O0 -g --coverage -fprofile-abs-path' exercise
	@cd build/coverage && gcov -b src/*.gcda test_convert_*-h35k_convert.gcda 2>/dev/null | \
	  awk -v prefix='$(CURDIR)/src/' '/^File / { path = substr($$2, 2, length($$2) - 2); next } \
	    /^Lines executed:/ { lines = substr($$0, 16); wanted = (index(path, prefix) == 1); next } \
	    /^Branches executed:/ { branches = substr($$0, 19); next } \
	    /^No branches/ { branches = "none"; next } \
	    /^Calls executed:|^No calls/ { if (wanted) { name = path; sub(/.*\//, "", name); \
	    if (!(name in seen)) { seen[name] = 1; \
	    printf "%-16s lines %-18s branches %s\n", name, lines, branches } } \
	    wanted = 0; next }'

clean:
	rm -rf build

$(BUILD)/h35k_check: $(CHECK_OBJECTS) $(BUILD)/libh35k.a
	$(CC) $(STRICT) $(CFLAGS) -o $@ $^ -lm

$(BUILD)/h35k_align_check: $(BUILD)/tests/h35k_align_check.o $(SHARED_OBJECTS) $(BUILD)/libh35k.a
	$(CC) $(STRICT) $(CFLAGS) -o $@ $^ -lm

$(BUILD)/h35k_presets_dump: $(PRESETS_OBJECTS) $(BUILD)/libh35k.a $(wildcard $(HARNESS_LIB))
	@test -f $(HARNESS_LIB) || { echo 'h35k_presets_dump needs $(HARNESS_LIB): run make -C $(RE)/harness' >&2; exit 1; }
	$(CXX) $(CFLAGS) -o $@ $(PRESETS_OBJECTS) $(BUILD)/libh35k.a $(HARNESS_LIB) -lm

$(BUILD)/h35k_record: $(RECORD_OBJECTS) $(BUILD)/libh35k.a $(wildcard $(HARNESS_LIB))
	@test -f $(HARNESS_LIB) || { echo 'h35k_record needs $(HARNESS_LIB): run make -C $(RE)/harness' >&2; exit 1; }
	$(CXX) $(CFLAGS) -o $@ $(RECORD_OBJECTS) $(BUILD)/libh35k.a $(HARNESS_LIB) -lm

$(HARNESS_LIB): harness
	@test -f $@

$(BUILD)/h35k_fixed_rate_live: $(BUILD)/tests/h35k_fixed_rate_live.o \
                             $(addprefix $(BUILD)/tests/,effect_longdigiplex.o effect_dualdigiplex.o \
                               effect_denseroom.o effect_ultratap.o effect_reverbfactory.o \
                               effect_banddelay.o) \
                             $(BUILD)/libh35k.a $(HARNESS_LIB)
	$(CXX) $(CFLAGS) -o $@ $^ -lm

$(BUILD)/h35k_multishift_live $(BUILD)/h35k_diatonicshift_live: $(BUILD)/%: $(BUILD)/tests/%.o \
                    $(BUILD)/tests/h35k_firmware.o $(BUILD)/libh35k.a $(HARNESS_LIB)
	$(CXX) $(CFLAGS) -o $@ $^ -lm

$(BUILD)/h35k_patchfactory_splice: $(BUILD)/tests/h35k_patchfactory_splice.o \
                                  $(addprefix $(BUILD)/tests/,firmware_patchfactory.o h35k_firmware.o \
                                    effect_patchfactory.o) \
                                  $(BUILD)/libh35k.a $(HARNESS_LIB)
	$(CXX) $(CFLAGS) -o $@ $^ -lm

$(BUILD)/h35k_modfactory_live $(BUILD)/h35k_shift_live: $(BUILD)/%: $(BUILD)/tests/%.o $(HARNESS_LIB)
	$(CXX) $(CFLAGS) -o $@ $^

$(addprefix $(BUILD)/,h35k_dualshift_replay h35k_patchfactory_live h35k_reverseshift_live \
                    h35k_tracker_live h35k_vocoder_live): $(BUILD)/%: $(BUILD)/tests/%.o $(BUILD)/libh35k.a $(HARNESS_LIB)
	$(CXX) $(CFLAGS) -o $@ $^ -lm

# The TMS32010 fixture comes from the harness's own MAME core, run alone.
$(TMS_RECORD): tests/h35k_tms32010_record.cpp tests/h35k_tms32010.h tests/h35k_fixture.h \
               $(BUILD)/tests/h35k_fixture.o $(HARNESS_LIB)
	$(CXX) -std=c++17 $(CFLAGS) -Wall -Wextra -Werror -Itests -Isrc -I$(RE)/harness/mame_shim \
	  -I$(MAME_TMS) -o $@ $< $(BUILD)/tests/h35k_fixture.o $(TMS_OBJECTS)

$(BUILD)/h35k_bench: $(BENCH_OBJECTS) $(BUILD)/libh35k.a
	$(CC) $(STRICT) $(CFLAGS) -o $@ $^ -lm

$(BUILD)/libh35k.a: $(LIB_OBJECTS)
	$(RM) $@
	ar rcs $@ $^

$(BUILD)/test_convert_%: tests/test_convert.c src/h35k_convert.c src/h35k_convert.h Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(CONVERT_FLAGS_$*) $(INCLUDES) -o $@ \
	  tests/test_convert.c src/h35k_convert.c -lm

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(LIB_FLAGS) $(DEPFLAGS) $(INCLUDES) -c $< -o $@

-include $(DEPS)

.PHONY: build install uninstall check-install check check-fixture benchmark-all-fx benchmark-fx \
        check-convert $(CONVERT_TARGETS) firmware record-all-fixtures record-fixture export-presets \
        dasm-tools ghidra-prepare ghidra-clean format static-check static-format static-cppcheck static-clang \
        static-gcc sanitize sanitize-gcc sanitize-clang exercise coverage clean
