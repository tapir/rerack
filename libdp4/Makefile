# Ensoniq DP/4 native library, checks and reverse-engineering workspace.

CC ?= cc
CXX ?= c++
CFLAGS ?= -O2 -g
GCC ?= gcc
GXX ?= g++
CLANG ?= clang
CLANGXX ?= clang++
CLANG_FORMAT ?= clang-format
CPPCHECK ?= cppcheck
AARCH64_CC ?= aarch64-linux-gnu-gcc
QEMU_AARCH64 ?= qemu-aarch64
AARCH64_SYSROOT ?= /usr/aarch64-linux-gnu
RISCV64_CC ?= riscv64-linux-gnu-gcc
QEMU_RISCV64 ?= qemu-riscv64
RISCV64_SYSROOT ?= /usr/riscv64-linux-gnu
JOBS ?= $(shell nproc)
PYTHON ?= python3
RUFF ?= ruff
UNIDASM ?= $(LOCAL_UNIDASM)
ESP_DISASSEMBLER ?= $(UNIDASM)
GHIDRA ?= /opt/ghidra
PYGHIDRA ?= $(HOME)/.local/share/gmajor2/pyghidra/bin/python
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr/local
LIBDIR ?= $(PREFIX)/lib
INCLUDEDIR ?= $(PREFIX)/include
VERSION := 0.1.0

RE := reverse_engineering
FIRMWARE := $(RE)/firmware
GHIDRA_PROJECT := $(RE)/ghidra/DP4.gpr
LOCAL_UNIDASM := build/harness/unidasm
BUILD ?= build/default

STRICT := -std=c17 -Wall -Wextra -Werror -Wpedantic -Wformat=2 -Wshadow -Wundef \
          -Wcast-qual -Wpointer-arith -Wwrite-strings -Wstrict-prototypes \
          -Wold-style-definition -Wmissing-prototypes -Wredundant-decls \
          -Wdouble-promotion -Wvla -Wswitch-enum -Wconversion -Wsign-conversion
CXX_STRICT := -std=c++17 -Wall -Wextra -Werror -Wpedantic -Wshadow -Wconversion -Wsign-conversion
DEPFLAGS := -MMD -MP
INCLUDES := -Isrc -Itests -I$(RE)/harness

LIB_OBJECTS := $(patsubst %.c,$(BUILD)/%.o,$(wildcard src/*.c))
LIB_HEADERS := $(filter-out src/rr_value.h,$(wildcard src/*.h))
DEPS := $(LIB_OBJECTS:.o=.d)
$(LIB_OBJECTS): LIB_FLAGS := -fPIC -fvisibility=hidden

PY_FILES := $(wildcard $(RE)/*.py)
C_FILES := $(wildcard src/*.c tests/*.c $(RE)/harness/*.c)
CPP_FILES := $(wildcard $(RE)/harness/*.cpp)
H_FILES := $(wildcard src/*.h tests/*.h $(RE)/harness/*.h)
FORMAT_FILES := $(C_FILES) $(CPP_FILES) $(H_FILES)

MACHINE := $(shell $(CC) -dumpmachine)
ARCH := $(if $(findstring x86_64,$(MACHINE)),x86_64,$(if $(findstring aarch64,$(MACHINE)),aarch64,))

CONVERT_VARIANTS := scalar
CONVERT_FLAGS_scalar := -DDP4_NO_SIMD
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
# $(call convert,<path>,<arguments>)
convert = if [ -n '$(CONVERT_NEEDS_$1)' ] && ! grep -qw '$(CONVERT_NEEDS_$1)' /proc/cpuinfo; then \
            printf 'convert         SKIP  %s: not on this CPU\n' '$(CONVERT_NAMES_$1)'; \
          else $(BUILD)/test_convert_$1 --expect '$(CONVERT_NAMES_$1)' $2; fi

CONVERT_NATIVE := $(addprefix check-convert-,$(CONVERT_VARIANTS))
CONVERT_QUICK := $(addprefix quick-convert-,$(CONVERT_VARIANTS))
CONVERT_TARGETS := $(CONVERT_NATIVE)
ifeq ($(ARCH),x86_64)
CONVERT_TARGETS += check-convert-neon check-convert-rvv
endif

RVV_ARCH := rv64gcv
RVV_ARCH_ZVE32F := rv64imafdc_zve32f
RVV_CPU = rv64,v=true,vlen=$1
RVV_CPU_ZVE32F := rv64,v=false,zve32f=true,vlen=128

SANITIZE_FLAGS := -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
                  -fno-omit-frame-pointer -DDP4_SANITIZED

.DEFAULT_GOAL := build
.DELETE_ON_ERROR:

build: $(BUILD)/libdp4.a

install: $(BUILD)/libdp4.a
	install -d $(DESTDIR)$(LIBDIR)/pkgconfig $(DESTDIR)$(INCLUDEDIR)/dp4
	install -m 644 $(BUILD)/libdp4.a $(DESTDIR)$(LIBDIR)/libdp4.a
	install -m 644 $(LIB_HEADERS) $(DESTDIR)$(INCLUDEDIR)/dp4/
	printf '%s\n' 'prefix=$(PREFIX)' 'libdir=$(LIBDIR)' 'includedir=$(INCLUDEDIR)' '' \
	  'Name: dp4' 'Description: Ensoniq DP/4 native effects and Q15 conversion' \
	  'Version: $(VERSION)' 'Cflags: -I$${includedir}/dp4' 'Libs: -L$${libdir} -ldp4 -lm' \
	  > $(DESTDIR)$(LIBDIR)/pkgconfig/dp4.pc

uninstall:
	rm -f $(DESTDIR)$(LIBDIR)/libdp4.a $(DESTDIR)$(LIBDIR)/pkgconfig/dp4.pc
	rm -rf $(DESTDIR)$(INCLUDEDIR)/dp4

INSTALL_CHECK := build/install-check

check-install:
	@rm -rf $(INSTALL_CHECK)
	@$(MAKE) --no-print-directory install PREFIX=$(CURDIR)/$(INSTALL_CHECK) >/dev/null
	@export PKG_CONFIG_PATH=$(CURDIR)/$(INSTALL_CHECK)/lib/pkgconfig && \
	  $(CC) $(STRICT) $(CFLAGS) $$($(PKG_CONFIG) --cflags dp4) -o $(INSTALL_CHECK)/host_c \
	    tests/test_install.c $$($(PKG_CONFIG) --libs dp4) && \
	  $(CXX) $(CXX_STRICT) $(CFLAGS) $$($(PKG_CONFIG) --cflags dp4) -o $(INSTALL_CHECK)/host_cxx \
	    -x c++ tests/test_install.c -x none $$($(PKG_CONFIG) --libs dp4) && \
	  $(INSTALL_CHECK)/host_c && $(INSTALL_CHECK)/host_cxx

check: check-signal check-esp-math check-fixture check-align check-tempo check-test-tools \
       check-convert-quick check-tables check-generated check-harness check-lift check-session

check-signal: $(BUILD)/test_signal
	@$(BUILD)/test_signal

check-esp-math: $(BUILD)/test_esp_math
	@$(BUILD)/test_esp_math

check-align: $(BUILD)/test_align
	@$(BUILD)/test_align

check-tempo: $(BUILD)/test_tempo
	@$(BUILD)/test_tempo

benchmark-all-fx: $(BUILD)/dp4_bench
	@$(BUILD)/dp4_bench

benchmark-fx: $(BUILD)/dp4_bench
	@if [ -z '$(FIXTURE)' ]; then echo 'usage: make benchmark-fx FIXTURE=<name>' >&2; exit 1; fi
	@$(BUILD)/dp4_bench $(FIXTURE)

check-fixture: $(BUILD)/dp4_check
	@$(BUILD)/dp4_check $(addprefix tests/fixtures/,$(addsuffix .bin,$(FIXTURE)))

check-test-tools: $(BUILD)/dp4_check $(BUILD)/dp4_bench
	@tmp=$$(mktemp -d) && trap 'rm -rf "$$tmp"' EXIT && \
	  mkdir -p "$$tmp/tests/fixtures" && \
	  ln -s $(abspath tests/fixtures/selftest.bin) "$$tmp/tests/fixtures/" && \
	  fails() { rc=0; "$$@" || rc=$$?; test "$$rc" -eq 1; } && \
	  (cd "$$tmp" && fails $(abspath $(BUILD)/dp4_check)) >/dev/null 2>&1 && \
	  fails $(BUILD)/dp4_check "$$tmp" >/dev/null 2>&1 && \
	  fails $(BUILD)/dp4_bench not-an-effect >/dev/null 2>&1

# The recorder is the harness binary: the fixture recorder linked with the OS/ESP
# co-simulation adapter, built at -O2 without sanitizers.
RECORDER_BUILD := $(BUILD)/harness-record
RECORDER := $(RECORDER_BUILD)-recorder/dp4_record_fw

recorder:
	@test -f $(FIRMWARE)/os_8000.bin || { echo 'no firmware: run make ghidra-prepare first' >&2; exit 1; }
	@$(MAKE) --no-print-directory -C $(RE)/harness OUT=$(CURDIR)/$(RECORDER_BUILD) dp4-record-fw >/dev/null

record-fixture: recorder
	@if [ -z '$(FIXTURE)' ]; then echo 'usage: make record-fixture FIXTURE=<name>' >&2; exit 1; fi
	@mkdir -p tests/fixtures
	@for name in $(FIXTURE); do \
	  DP4_FIRMWARE_DIR=$(CURDIR)/$(FIRMWARE) $(RECORDER) $$name tests/fixtures/$$name.bin || exit 1; \
	done

record-all-fixtures: recorder
	@mkdir -p tests/fixtures
	@export DP4_FIRMWARE_DIR=$(CURDIR)/$(FIRMWARE); \
	names=$$($(RECORDER) --list) && test -n "$$names" && \
	printf '%s\n' "$$names" | xargs -P $(JOBS) -I{} $(RECORDER) {} tests/fixtures/{}.bin

check-convert-quick: $(CONVERT_QUICK)

$(CONVERT_QUICK): quick-convert-%: $(BUILD)/test_convert_%
	@$(call convert,$*,)

check-convert: $(CONVERT_TARGETS)

$(CONVERT_NATIVE): check-convert-%: $(BUILD)/test_convert_%
	@$(call convert,$*,--exhaustive)

ifeq ($(ARCH),x86_64)
check-convert-neon:
	@mkdir -p $(BUILD)
	@if command -v $(AARCH64_CC) >/dev/null 2>&1 && command -v $(QEMU_AARCH64) >/dev/null 2>&1; then \
	  $(AARCH64_CC) $(STRICT) $(CFLAGS) -static $(INCLUDES) -o $(BUILD)/test_convert_neon_aarch64 \
	    tests/test_convert.c src/dp4_convert.c -lm && \
	  $(QEMU_AARCH64) $(BUILD)/test_convert_neon_aarch64 --expect NEON --exhaustive; \
	else \
	  printf 'convert         SKIP  NEON: no %s or %s\n' '$(AARCH64_CC)' '$(QEMU_AARCH64)'; \
	fi

check-convert-rvv:
	@mkdir -p $(BUILD)
	@if command -v $(RISCV64_CC) >/dev/null 2>&1 && command -v $(QEMU_RISCV64) >/dev/null 2>&1; then \
	  $(RISCV64_CC) $(STRICT) $(CFLAGS) -march=$(RVV_ARCH) -static $(INCLUDES) \
	    -o $(BUILD)/test_convert_rvv_riscv64 tests/test_convert.c src/dp4_convert.c -lm && \
	  $(RISCV64_CC) $(STRICT) $(CFLAGS) -march=$(RVV_ARCH_ZVE32F) -static $(INCLUDES) \
	    -o $(BUILD)/test_convert_zve32f_riscv64 tests/test_convert.c src/dp4_convert.c -lm && \
	  $(QEMU_RISCV64) -cpu $(call RVV_CPU,128) $(BUILD)/test_convert_rvv_riscv64 \
	    --expect RVV --exhaustive && \
	  $(QEMU_RISCV64) -cpu $(call RVV_CPU,1024) $(BUILD)/test_convert_rvv_riscv64 --expect RVV && \
	  $(QEMU_RISCV64) -cpu $(RVV_CPU_ZVE32F) $(BUILD)/test_convert_zve32f_riscv64 --expect RVV; \
	else \
	  printf 'convert         SKIP  RVV: no %s or %s\n' '$(RISCV64_CC)' '$(QEMU_RISCV64)'; \
	fi
endif

# A plain checkout skips firmware-backed checks and still runs the offline checks.
HAVE_FIRMWARE := $(wildcard $(FIRMWARE)/os_8000.bin)

check-harness:
	@if [ -n '$(HAVE_FIRMWARE)' ]; then \
	  $(MAKE) -C $(RE)/harness check param2-check param3-check param4-check multi-check; \
	else echo 'check-harness  SKIP  no firmware (make ghidra-prepare)'; fi

# The lookup tables in src/ are generated from ROM bank 9: regenerate them and
# require byte-identical files.
check-tables:
	@if [ -n '$(HAVE_FIRMWARE)' ]; then \
	  mkdir -p build/tables && \
	  $(PYTHON) $(RE)/gen_param_tables.py --ucode $(FIRMWARE)/ucode.bin \
	    --output-dir build/tables || exit 1; \
	  for suffix in '' _ops1 _ops2 _ops3 _ops4; do \
	    cmp -s build/tables/dp4_param_tables$$suffix.c src/dp4_param_tables$$suffix.c || { \
	      echo "check-tables    FAIL  src/dp4_param_tables$$suffix.c differs from the ROM"; exit 1; }; \
	  done; echo 'check-tables    PASS  5 generated table files equal the ROM'; \
	else echo 'check-tables    SKIP  no firmware (make ghidra-prepare)'; fi

# The effect modules in src/ and their test descriptions in tests/ are gen_effect.py's
# output: regenerate all of them from the firmware decode into build/ (so clang-format
# finds the repository style) and require byte-identical files.
GENERATED := build/generated
GENERATED_REST_DUMP := $(CURDIR)/build/harness/dp4_rest_dump

check-generated:
ifeq ($(HAVE_FIRMWARE),)
	@echo 'check-generated SKIP  no firmware (make ghidra-prepare)'
else
	@$(MAKE) --no-print-directory -C $(RE)/harness OUT=../../build/harness pilot-rest-dump >/dev/null || exit 1
	@rm -rf $(GENERATED) && mkdir -p $(GENERATED)
	@$(PYTHON) $(RE)/gen_effect.py --all --jobs $(JOBS) --rest-dump $(GENERATED_REST_DUMP) \
	  --root $(CURDIR)/$(GENERATED) >/dev/null || exit 1
	@files=$$(cd $(GENERATED) && find src tests -type f | sort); \
	test -n "$$files" || { echo 'check-generated FAIL  the generator wrote nothing'; exit 1; }; \
	fail=0; \
	for file in $$files; do \
	  cmp -s $(GENERATED)/$$file $$file || { \
	    echo "check-generated FAIL  $$file differs from the firmware decode"; fail=1; }; \
	done; \
	test $$fail -eq 0 || exit 1; \
	echo "check-generated PASS  $$(printf '%s\n' $$files | wc -l) generated files equal the firmware decode"
endif

check-lift:
	@if [ -n '$(HAVE_FIRMWARE)' ]; then $(MAKE) -C $(RE)/harness lift-check; \
	else echo 'check-lift     SKIP  no firmware (make ghidra-prepare)'; fi

check-session:
	@if [ -n '$(HAVE_FIRMWARE)' ]; then $(MAKE) -C $(RE)/harness session-check; \
	else echo 'check-session  SKIP  no firmware (make ghidra-prepare)'; fi

PRESET_EXPORT := build/factory_presets.json

export-presets:
	@if [ -z '$(HAVE_FIRMWARE)' ]; then echo 'export-presets SKIP  no firmware (make ghidra-prepare)'; exit 0; fi
	@$(PYTHON) $(RE)/export_presets.py --output $(PRESET_EXPORT)

# The tail model (the corrected core against the library's windows) and the export's
# own decode against the OS's recall.
check-export-presets: export-presets
	@if [ -z '$(HAVE_FIRMWARE)' ]; then echo 'check-export-presets SKIP  no firmware'; exit 0; fi
	@$(MAKE) --no-print-directory -C $(RE)/harness tail-probe factory-preset-dump >/dev/null
	@$(PYTHON) $(RE)/tail_windows.py --check
	@$(PYTHON) $(RE)/export_presets.py --output $(PRESET_EXPORT) --verify

# The harness's own recall and rendering of the ROM's 1U presets, one JSON line per
# preset: each opt-in check below renders the same lines per run and keeps no file.
PRESET_AUDIO_DUMP := $(CURDIR)/$(RECORDER_BUILD)/preset_audio_dump

$(PRESET_AUDIO_DUMP): FORCE
	@test -f $(FIRMWARE)/os_8000.bin || { echo 'no firmware: run make ghidra-prepare first' >&2; exit 1; }
	@$(MAKE) --no-print-directory -C $(RE)/harness OUT=$(CURDIR)/$(RECORDER_BUILD) \
	  $(PRESET_AUDIO_DUMP) >/dev/null

# Opt-in: the recorder's audio against the same script rendered through libdp4.
check-preset-audio: $(BUILD)/dp4_preset_audio $(PRESET_AUDIO_DUMP)
	@test -f $(FIRMWARE)/os_8000.bin || { echo 'check-preset-audio SKIP  no firmware (make ghidra-prepare)'; exit 0; }
	@$(PRESET_AUDIO_DUMP) $(CURDIR)/$(FIRMWARE) | $(BUILD)/dp4_preset_audio

# Opt-in: build each preset from its exported JSON alone and compare with the recorder's
# audio, which proves the block and the two cables the export names.
check-preset-wiring: export-presets $(BUILD)/dp4_preset_json $(PRESET_AUDIO_DUMP)
	@test -f $(FIRMWARE)/os_8000.bin || { echo 'check-preset-wiring SKIP  no firmware (make ghidra-prepare)'; exit 0; }
	@tmp=$$(mktemp) && trap 'rm -f "$$tmp"' EXIT && \
	  $(PRESET_AUDIO_DUMP) $(CURDIR)/$(FIRMWARE) > $$tmp && \
	  $(BUILD)/dp4_preset_json $(PRESET_EXPORT) $$tmp

sanitize: sanitize-gcc sanitize-clang

sanitize-gcc:
	@$(MAKE) --no-print-directory -j$(JOBS) BUILD=build/sanitize-gcc CC='$(GCC)' CXX='$(GXX)' \
	  CFLAGS='$(SANITIZE_FLAGS)' exercise

sanitize-clang:
	@$(MAKE) --no-print-directory -j$(JOBS) BUILD=build/sanitize-clang CC='$(CLANG)' CXX='$(CLANGXX)' \
	  CFLAGS='$(SANITIZE_FLAGS)' exercise

exercise: check-signal check-esp-math check-fixture check-align check-tempo check-convert-quick \
          check-harness

format:
	@$(RUFF) format $(PY_FILES)
	@if [ -n '$(FORMAT_FILES)' ]; then $(CLANG_FORMAT) -i $(FORMAT_FILES); fi

static-check: static-format static-python static-cppcheck static-clang static-gcc

static-format:
	@$(RUFF) format --check $(PY_FILES)
	@if [ -n '$(FORMAT_FILES)' ]; then $(CLANG_FORMAT) --dry-run --Werror $(FORMAT_FILES); fi

static-python:
	@$(RUFF) check $(PY_FILES)

static-cppcheck:
	@$(CPPCHECK) --enable=warning,style,performance,portability \
	  --inline-suppr --error-exitcode=1 --suppress=missingIncludeSystem --quiet \
	  --std=c11 $(INCLUDES) $(C_FILES)

clang_check = $(CLANG) $(STRICT) $(INCLUDES) $1 -fsyntax-only $2 && \
              $(CLANG) --analyze -Xclang -analyzer-werror -Xclang -analyzer-output=text \
                -o /dev/null -std=c17 $(INCLUDES) $1 $2

gcc_check = $1 $(STRICT) -O2 $(INCLUDES) $2 -c $3 -o /dev/null && \
            $1 $(STRICT) -O0 -fanalyzer $(INCLUDES) $2 -c $3 -o /dev/null

# Generated kernels (src/*_pass.c, src/dp4_tail_slots.c): the clang analyzer reports
# dead stores and values it cannot follow through the unrolled pipeline and cannot be
# told otherwise; GCC's analyzer and cppcheck still cover them.
ANALYZE_FILES := $(filter-out src/%_pass.c src/dp4_tail_slots.c,$(C_FILES))

static-clang:
	@printf '%s\n' $(ANALYZE_FILES) | xargs -P $(JOBS) -n 1 sh -c '$(call clang_check,,"$$0")'
ifeq ($(ARCH),x86_64)
	@for flags in -DDP4_NO_SIMD -march=x86-64-v3 -march=x86-64-v4; do \
	  $(call clang_check,$$flags,src/dp4_convert.c) || exit 1; \
	done
	@if [ -d $(AARCH64_SYSROOT) ]; then \
	  $(call clang_check,--target=aarch64-linux-gnu --sysroot=$(AARCH64_SYSROOT),src/dp4_convert.c); \
	else \
	  echo 'SKIP static-clang NEON path: no $(AARCH64_SYSROOT)'; \
	fi
	@if [ -d $(RISCV64_SYSROOT) ]; then \
	  for arch in $(RVV_ARCH) $(RVV_ARCH_ZVE32F); do \
	    $(call clang_check,--target=riscv64-linux-gnu -march=$$arch --sysroot=$(RISCV64_SYSROOT),src/dp4_convert.c) || exit 1; \
	  done; \
	else \
	  echo 'SKIP static-clang RVV path: no $(RISCV64_SYSROOT)'; \
	fi
else
	@echo 'SKIP static-clang: the other conversion paths are checked on x86-64 only'
endif
	@echo 'static-clang: $(words $(ANALYZE_FILES)) files clean'

static-gcc:
	@printf '%s\n' $(C_FILES) | xargs -P $(JOBS) -n 1 sh -c '$(call gcc_check,$(GCC),,"$$0")'
ifeq ($(ARCH),x86_64)
	@for flags in -DDP4_NO_SIMD -march=x86-64-v3 -march=x86-64-v4; do \
	  $(call gcc_check,$(GCC),$$flags,src/dp4_convert.c) || exit 1; \
	done
	@if command -v $(AARCH64_CC) >/dev/null 2>&1; then \
	  $(call gcc_check,$(AARCH64_CC),,src/dp4_convert.c); \
	else \
	  echo 'SKIP static-gcc NEON path: no $(AARCH64_CC)'; \
	fi
	@if command -v $(RISCV64_CC) >/dev/null 2>&1; then \
	  for arch in $(RVV_ARCH) $(RVV_ARCH_ZVE32F); do \
	    $(call gcc_check,$(RISCV64_CC),-march=$$arch,src/dp4_convert.c) || exit 1; \
	  done; \
	else \
	  echo 'SKIP static-gcc RVV path: no $(RISCV64_CC)'; \
	fi
else
	@echo 'SKIP static-gcc: the other conversion paths are checked on x86-64 only'
endif
	@echo 'static-gcc: $(words $(C_FILES)) files clean'

firmware:
	@$(PYTHON) $(RE)/fetch_firmware.py

$(LOCAL_UNIDASM): FORCE
	@$(MAKE) --no-print-directory -C $(RE)/harness OUT=$(abspath $(@D)) unidasm

.PHONY: FORCE
FORCE:

ghidra-prepare: firmware $(filter $(LOCAL_UNIDASM),$(UNIDASM) $(ESP_DISASSEMBLER))
	@$(PYTHON) $(RE)/build_ghidra.py --firmware $(FIRMWARE) --prepare build/ghidra
	@$(PYTHON) $(RE)/build_workspace.py --input $(FIRMWARE) --output $(RE) \
	  --unidasm $(UNIDASM) --esp-disassembler $(ESP_DISASSEMBLER)
	@mkdir -p build/ghidra
	@dd if=$(FIRMWARE)/ucode.bin of=build/ghidra/ucode_bank9.bin bs=8192 skip=9 count=1 2>/dev/null
	@$(UNIDASM) -arch hd6301 -basepc 0x2000 -lower build/ghidra/ucode_bank9.bin > $(RE)/asm/ucode_bank9.asm
	@$(PYTHON) $(RE)/algparams.py
	@if [ -e $(GHIDRA_PROJECT) ]; then \
	  echo '$(GHIDRA_PROJECT) exists and is kept'; \
	elif [ -d $(GHIDRA) ] && $(PYGHIDRA) -c 'import pyghidra' 2>/dev/null; then \
	  $(PYGHIDRA) $(RE)/build_ghidra.py --ghidra $(GHIDRA) --firmware $(FIRMWARE); \
	else \
	  echo 'SKIP the Ghidra project: it needs Ghidra in $(GHIDRA) and PyGhidra in $(PYGHIDRA)'; \
	  echo '     (GHIDRA= and PYGHIDRA= move them; reverse_engineering/README.md has details)'; \
	fi

ghidra-clean:
	rm -rf build/ghidra $(FIRMWARE) \
	  $(addprefix $(RE)/,asm callgraph manifest.csv memory_map.csv entrypoints.csv seeds.csv)

# gcov runs inside build/coverage, so the sources are recorded by absolute path.
coverage:
	@rm -rf build/coverage
	@$(MAKE) --no-print-directory BUILD=build/coverage \
	  CFLAGS='-O0 -g --coverage -fprofile-abs-path' check-esp-math check-fixture
	@cd build/coverage && gcov -b src/*.gcda 2>/dev/null | \
	  awk -v prefix='$(CURDIR)/src/' '/^File / { path = substr($$2, 2, length($$2) - 2); next } \
	    /^Lines executed:/ { lines = substr($$0, 16); wanted = (index(path, prefix) == 1); next } \
	    /^Branches executed:/ { branches = substr($$0, 19); next } \
	    /^No branches/ { branches = "none"; next } \
	    /^Calls executed:|^No calls/ { if (wanted) { name = path; sub(/.*\//, "", name); \
	    if (!(name in seen)) { seen[name] = 1; \
	    printf "%-30s lines %-18s branches %s\n", name, lines, branches } } \
	    wanted = 0; next }'

clean:
	rm -rf build

$(BUILD)/libdp4.a: $(LIB_OBJECTS)
	$(RM) $@
	ar rcs $@ $^

$(BUILD)/test_signal: tests/test_signal.c tests/dp4_signal.c tests/dp4_signal.h Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(INCLUDES) -o $@ tests/test_signal.c tests/dp4_signal.c -lm

EFFECT_TEST_SOURCES := tests/dp4_signal.c tests/dp4_selftest.c $(wildcard tests/effect_*.c)
CHECK_SOURCES := tests/dp4_check.c tests/dp4_fixture.c $(EFFECT_TEST_SOURCES)
BENCH_SOURCES := tests/dp4_bench.c $(EFFECT_TEST_SOURCES)
ALIGN_SOURCES := tests/test_align.c $(EFFECT_TEST_SOURCES)

$(BUILD)/dp4_check: $(CHECK_SOURCES) $(wildcard tests/*.h src/*.h) $(BUILD)/libdp4.a Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(INCLUDES) -o $@ $(CHECK_SOURCES) $(BUILD)/libdp4.a -lm

PRESET_AUDIO_SOURCES := tests/dp4_preset_audio.c tests/dp4_selftest.c \
                        $(wildcard tests/effect_*.c)

$(BUILD)/dp4_preset_audio: $(PRESET_AUDIO_SOURCES) $(wildcard tests/*.h src/*.h) $(BUILD)/libdp4.a Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(INCLUDES) -o $@ $(PRESET_AUDIO_SOURCES) $(BUILD)/libdp4.a -lm

# The export's own wiring, rendered from build/factory_presets.json against the audio
# the harness recorded: the check that says which form each preset can claim.
PRESET_JSON_SOURCES := tests/dp4_preset_json.c tests/dp4_selftest.c \
                       $(wildcard tests/effect_*.c)

$(BUILD)/dp4_preset_json: $(PRESET_JSON_SOURCES) $(wildcard tests/*.h src/*.h) $(BUILD)/libdp4.a Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(INCLUDES) -o $@ $(PRESET_JSON_SOURCES) $(BUILD)/libdp4.a -lm

$(BUILD)/test_align: $(ALIGN_SOURCES) $(wildcard tests/*.h src/*.h) $(BUILD)/libdp4.a Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(INCLUDES) -o $@ $(ALIGN_SOURCES) $(BUILD)/libdp4.a -lm

$(BUILD)/test_tempo: tests/test_tempo.c $(wildcard tests/*.h src/*.h) $(BUILD)/libdp4.a Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(INCLUDES) -o $@ tests/test_tempo.c $(BUILD)/libdp4.a -lm

$(BUILD)/dp4_bench: $(BENCH_SOURCES) $(wildcard tests/*.h src/*.h) $(BUILD)/libdp4.a Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(INCLUDES) -o $@ $(BENCH_SOURCES) $(BUILD)/libdp4.a -lm

$(BUILD)/test_esp_math: tests/test_esp_math.c src/dp4_esp_math.h src/dp4_esp_core.h src/dp4_esp_state.h Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(INCLUDES) -o $@ tests/test_esp_math.c

$(BUILD)/test_convert_%: tests/test_convert.c src/dp4_convert.c src/dp4_convert.h Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(CONVERT_FLAGS_$*) $(INCLUDES) -o $@ \
	  tests/test_convert.c src/dp4_convert.c -lm

$(BUILD)/src/%.o: src/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(STRICT) $(CFLAGS) $(LIB_FLAGS) $(DEPFLAGS) $(INCLUDES) -c $< -o $@

-include $(DEPS)

.PHONY: build install uninstall check-install check check-signal check-esp-math check-fixture check-align \
        check-tempo check-test-tools \
        benchmark-all-fx benchmark-fx \
        record-fixture record-all-fixtures recorder check-lift check-session check-tables check-generated \
        check-convert-quick $(CONVERT_QUICK) \
        check-convert $(CONVERT_TARGETS) check-harness sanitize sanitize-gcc sanitize-clang \
        exercise format static-check static-format static-python static-cppcheck static-clang \
        static-gcc firmware ghidra-prepare ghidra-clean coverage clean \
        export-presets check-export-presets check-preset-audio check-preset-wiring
