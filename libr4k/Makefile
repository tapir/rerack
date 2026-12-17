# Reverb 4000 native effects: build, offline checks and firmware recording.
#
#   make build                build the static library (the default)
#   make install              install the library, headers and pkg-config file under PREFIX,
#                             DESTDIR-aware; make uninstall removes them
#   make check-install        test the installed library from C and C++
#   make check                replay all fixtures, run the offline diagnostics and the
#                             fixture rejection tests
#   make check-fixture FIXTURE=<name>  replay one or more named fixtures
#   make check-internals      the host checks and the lower-level stage fixtures
#   make benchmark BENCH_RATE=48      time the seven effects in ns per stereo frame
#   make record-fixtures      record the stage fixtures into BUILD from the firmware
#   make check-live           rerecord and compare the firmware fixtures
#   make verify-all-presets   compare all factory presets in the emulator
#   make export-presets       write every factory preset as a plugin chain
#   make verify-automation    rerecord and compare the mid-stream edit fixtures
#   make ghidra-prepare       download and extract the reference inputs
#   make check-convert        check all float-to-Q23 conversion backends
#   make format               apply clang-format and ruff format
#   make static-check         format check, cppcheck, clang and gcc warnings and analyzers
#   make sanitize             every check and the quick converter tests under ASan and
#                             UBSan, with gcc and clang
#   make coverage             gcov line and branch coverage of src/
#   make clean                remove every build artifact

CC ?= cc
AR ?= ar
GCC ?= gcc
CLANG ?= clang
CLANG_FORMAT ?= clang-format
CPPCHECK ?= cppcheck
JOBS ?= $(shell nproc)
PYTHON ?= python3
BUILD ?= build/default
PREFIX ?= /usr/local
LIBDIR ?= $(PREFIX)/lib
INCLUDEDIR ?= $(PREFIX)/include
PKG_CONFIG ?= pkg-config
VERSION := 0.2.0
CFLAGS ?= -O2 -g
STRICT := -std=c17 -Wall -Wextra -Werror -Wpedantic -Wformat=2 -Wshadow -Wundef \
  -Wcast-qual -Wpointer-arith -Wwrite-strings -Wstrict-prototypes \
  -Wold-style-definition -Wmissing-prototypes -Wredundant-decls \
  -Wdouble-promotion -Wvla -Wswitch-enum -Wconversion -Wsign-conversion
C_DIRS := src tests reverse_engineering/harness
C_FILES := $(foreach dir,$(C_DIRS),$(wildcard $(dir)/*.c))
HEADERS := $(foreach dir,$(C_DIRS),$(wildcard $(dir)/*.h))
# The recorder includes the H8 simulator's headers, which only an H8_ROOT build provides.
H8_C_FILES := tests/r4k_record.c
NATIVE_C_FILES := $(filter-out $(H8_C_FILES),$(C_FILES))
CPPFLAGS += $(addprefix -I,$(C_DIRS))
DSP_LIBS ?= -ldsp56300_emu_ffi -ldl -lpthread -lm
AARCH64_CC ?= aarch64-linux-gnu-gcc
QEMU_AARCH64 ?= qemu-aarch64
AARCH64_SYSROOT ?= /usr/aarch64-linux-gnu
RISCV64_CC ?= riscv64-linux-gnu-gcc
QEMU_RISCV64 ?= qemu-riscv64
RISCV64_SYSROOT ?= /usr/riscv64-linux-gnu
MACHINE := $(shell $(CC) -dumpmachine)
ARCH := $(if $(findstring x86_64,$(MACHINE)),x86_64,$(if $(findstring aarch64,$(MACHINE)),aarch64,))
H8_ROOT ?= build/h8-gdb
H8_BUILD := $(H8_ROOT)/build
H8_INCLUDES := -isystem $(H8_ROOT)/src/include -isystem $(H8_BUILD)/sim -isystem $(H8_BUILD)/bfd
H8_ARCHIVES := $(addprefix $(H8_BUILD)/,sim/h8300/libsim.a bfd/.libs/libbfd.a opcodes/.libs/libopcodes.a libsframe/.libs/libsframe.a gnulib/import/libgnu.a libiberty/libiberty.a)
DOWNLOAD_DIR := reverse_engineering/downloads
ARCHIVE_URL := https://archive.org/download/4000reverb
WIZ := $(DOWNLOAD_DIR)/R4k_v111.wiz
MANUAL := $(DOWNLOAD_DIR)/4000reverb-manual.pdf
DSP_DIR := reverse_engineering/firmware
DSP_IMAGES := $(addprefix $(DSP_DIR)/dsp_,$(addsuffix .be24.bin,ambiator dvr2 nonlin2 reverb4 vss3 vss4_48k vss4_96k vss4ts))
PRESET_EFFECTS := ambiator dvr2 nonlin2 reverb4 vss3 vss4 vss4ts
PRESET_VERIFY_TARGETS := $(addprefix verify-,$(addsuffix -presets,$(PRESET_EFFECTS)))
PRESET_RECORD_TARGETS := $(addprefix record-,$(addsuffix -preset,$(PRESET_EFFECTS)))
PRESET_CHECK := $(BUILD)/r4k_check
PRESET_DIAGNOSTICS := $(addsuffix _preset,$(PRESET_EFFECTS))
PRESET_ambiator := ambiator-box 0x0562d4
PRESET_dvr2 := dvr2-preset 0x04ee94
PRESET_nonlin2 := nonlin2-tight 0x063754
PRESET_reverb4 := reverb4-soft-hall 0x04f094
PRESET_vss3 := vss3-preset 0x04f294
PRESET_vss4 := vss4-preset 0x0584d4
PRESET_vss4ts := vss4ts-dual-plate 0x05ff14
PRESET_CAPTURE_NAMES := $(foreach effect,$(PRESET_EFFECTS),$(firstword $(PRESET_$(effect))))
DSP_HARNESS := $(addprefix reverse_engineering/harness/,r4k_dsp.c r4k_dsp.h r4k_dsp_io.h)
FIXTURES := tests/fixtures
AMB_IMAGE := $(DSP_DIR)/dsp_ambiator.be24.bin
BOX_OFFSET := $(word 2,$(PRESET_ambiator))
PRESET_IMAGE ?= $(AMB_IMAGE)
PRESET_OFFSET ?= $(BOX_OFFSET)
PRESET_RATE ?= 48
BENCH_RATE ?= 48
LIB_OBJECTS := $(patsubst %.c,$(BUILD)/%.o,$(wildcard src/*.c))
TEST_OBJECTS := $(patsubst %.c,$(BUILD)/%.o,$(wildcard tests/*.c))
LIB_HEADERS := src/r4k.h src/r4k_base.h src/r4k_convert.h src/r4k_device.h src/r4k_dsp_math.h \
  src/r4k_input_dc.h src/r4k_job.h src/r4k_vss4_core.h src/rr_device.h \
  $(foreach effect,$(PRESET_EFFECTS),src/r4k_$(effect).h src/r4k_$(effect)_setup.h)
CXX_STRICT := -std=c++17 -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion -Wsign-conversion

# r4k_convert.c picks its path when it is compiled, so every path gets its own test binary.
CONVERT_VARIANTS := scalar
CONVERT_FLAGS_scalar := -DR4K_NO_SIMD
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
CONVERT_NEEDS_neon :=
CONVERT_NAMES_neon := NEON
endif

# $(call convert,<path>,<arguments>)
convert = if [ -n '$(CONVERT_NEEDS_$1)' ] && ! grep -qw '$(CONVERT_NEEDS_$1)' /proc/cpuinfo; then \
            printf 'convert         SKIP  %s: not on this CPU\n' '$(CONVERT_NAMES_$1)'; \
          else $(BUILD)/test_convert_$1 --expect '$(CONVERT_NAMES_$1)' $2; fi

CONVERT_BINS := $(foreach v,$(CONVERT_VARIANTS),$(BUILD)/test_convert_$(v))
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

.PHONY: build install uninstall check-install extract workspace ghidra-prepare check check-fixture check-rate-reset check-fixture-rejection check-host check-internals check-live benchmark record-fixtures reference-ambiator reference-preset reference-presets \
	$(PRESET_RECORD_TARGETS) record-preset-stress record-dvr2-legacy record-controls record-automation verify-automation \
	verify-factory-presets verify-all-presets verify-params record-params record-vss3-params \
	verify-ambiator-params record-ambiator-params verify-vss4ts-params record-vss4ts-params \
	verify-nonlin2-params record-nonlin2-params verify-reverb4-params record-reverb4-params \
	verify-setup verify-panel-bounds record-panel-bounds record-audio-coverage verify-edit-coverage verify-status verify-vss4-startup verify-vss4ts-types $(PRESET_VERIFY_TARGETS) \
	export-presets verify-export-presets \
	check-swf verify-swf format static-check static-format static-cppcheck static-clang static-gcc \
	sanitize sanitize-gcc sanitize-clang exercise coverage clean check-convert $(CONVERT_TARGETS)
build: $(BUILD)/libr4k.a

install: $(BUILD)/libr4k.a
	install -d "$(DESTDIR)$(LIBDIR)/pkgconfig" "$(DESTDIR)$(INCLUDEDIR)/r4k"
	install -m 644 $< "$(DESTDIR)$(LIBDIR)/libr4k.a"
	install -m 644 $(LIB_HEADERS) "$(DESTDIR)$(INCLUDEDIR)/r4k/"
	printf '%s\n' 'prefix=$(PREFIX)' 'libdir=$(LIBDIR)' 'includedir=$(INCLUDEDIR)' \
	  '' 'Name: r4k' 'Description: Native Reverb 4000 effects' 'Version: $(VERSION)' \
	  'Libs: -L$${libdir} -lr4k -lm' 'Cflags: -I$${includedir}/r4k' \
	  > "$(DESTDIR)$(LIBDIR)/pkgconfig/r4k.pc"

uninstall:
	rm -f "$(DESTDIR)$(LIBDIR)/libr4k.a" "$(DESTDIR)$(LIBDIR)/pkgconfig/r4k.pc" \
	  $(addprefix "$(DESTDIR)$(INCLUDEDIR)/r4k/",$(notdir $(LIB_HEADERS)))

check-install: $(BUILD)/libr4k.a
	@for header in $(notdir $(wildcard src/r4k_*_setup.h)); do \
	  grep -q "#include \"$$header\"" src/r4k.h || \
	    { echo "check-install: r4k.h does not include $$header" >&2; exit 1; }; \
	done
	@set -e; stage=$$(mktemp -d '$(abspath $(BUILD))/install.XXXXXX'); \
	  trap 'rm -r -- "$$stage"' EXIT; \
	  $(MAKE) --no-print-directory install PREFIX="$$stage" \
	    LIBDIR="$$stage/lib" INCLUDEDIR="$$stage/include" DESTDIR=; \
	  export PKG_CONFIG_LIBDIR="$$stage/lib/pkgconfig" PKG_CONFIG_PATH=; \
	  flags=$$($(PKG_CONFIG) --cflags --libs r4k); \
	  $(CC) $(STRICT) $(CFLAGS) tests/test_install.c $$flags -o "$$stage/host_c"; \
	  $(CXX) $(CXX_STRICT) $(CFLAGS) -x c++ tests/test_install.c \
	    $$flags -o "$$stage/host_cxx"; \
	  "$$stage/host_c"; "$$stage/host_cxx"

$(BUILD)/libr4k.a: $(LIB_OBJECTS) Makefile
	rm -f $@.tmp
	$(AR) rcs $@.tmp $(LIB_OBJECTS)
	mv $@.tmp $@

$(BUILD)/src/%.o: src/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(STRICT) -fPIC -fvisibility=hidden -MMD -MP -c $< -o $@

$(BUILD)/tests/%.o: tests/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(STRICT) -MMD -MP -c $< -o $@

.SECONDARY: $(TEST_OBJECTS)
-include $(LIB_OBJECTS:.o=.d) $(TEST_OBJECTS:.o=.d)

$(WIZ): private SHA256 := 28d2f5447196ae3e20861be48d435c27f57e4e119dcc2ea24972787c14632e21
$(MANUAL): private SHA256 := 3639f2bfcef4504fdf66551adfe260c7d13f3b2c7c2847cc557aa7f5ecad646c
$(WIZ) $(MANUAL):
	@mkdir -p "$(@D)"
	@set -e; tmp=$$(mktemp "$@.XXXXXX"); \
		trap 'rm -f -- "$$tmp"' EXIT; \
		curl --fail --location --silent --show-error --retry 2 --connect-timeout 10 --max-time 60 \
			--output "$$tmp" "$(ARCHIVE_URL)/$(@F)"; \
		printf '%s  %s\n' "$(SHA256)" "$$tmp" | sha256sum --check --status || \
			{ echo "SHA-256 mismatch: $@" >&2; exit 1; }; \
		mv -- "$$tmp" "$@"

extract: $(WIZ)
	$(PYTHON) reverse_engineering/extract_wiz.py "$(WIZ)" "$(DSP_DIR)"

workspace: $(WIZ)
	$(PYTHON) reverse_engineering/build_workspace.py --wiz "$(WIZ)"

ghidra-prepare: $(MANUAL) extract workspace

$(BUILD)/test_%: $(BUILD)/tests/test_%.o $(BUILD)/libr4k.a
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/test_convert_%: tests/test_convert.c src/r4k_convert.c src/r4k_convert.h Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(STRICT) $(LDFLAGS) $(CONVERT_FLAGS_$*) -o $@ \
	  tests/test_convert.c src/r4k_convert.c -lm

HOST_CHECKS := process align panel_bounds convert ambiator_params ambiator_design_a ambiator_design_b \
  ambiator_design_c dvr2_params nonlin2_params reverb4_params vss3_params \
  vss4_params vss4_long_params vss4ts_params dvr2_live nonlin2_live vss3_live vss4_live vss4ts_live
FIXTURE_DIAGNOSTICS := $(PRESET_DIAGNOSTICS) swf dsp_shared ambiator ambiator_design_writer nonlin2 \
  dvr2 dvr2_tank reverb4 reverb4_engine vss3 vss3_tail vss4 vss4_modulation vss4_resampler vss4ts_tail
DIAG_OBJECTS := $(addprefix $(BUILD)/diagnostics/,$(addsuffix .o,$(HOST_CHECKS) $(FIXTURE_DIAGNOSTICS)))
PRESET_RATES := 44.1 48 88.2 96
VSS4TS_TYPE_CASES := $(foreach type,1 3 4 5 6 7,vss4ts-type-$(type),vss4ts,0x05ff14,0,$(type),edit)
AUTOMATION_CASES := \
  ambiator-edit,ambiator,0x0562d4,1,-40,edit \
  ambiator-size,ambiator,0x0562d4,0,75,edit \
  ambiator-type,ambiator,0x0562d4,5,1,edit \
  ambiator-material,ambiator,0x0562d4,6,3,edit \
  ambiator-diffusion,ambiator,0x0562d4,4,2,edit \
  ambiator-diffusion-off,ambiator,0x0562d4,4,0,edit \
  ambiator-wet,ambiator,0x0562d4,3,-18,edit \
  ambiator-wet-off,ambiator,0x0562d4,3,-100,edit \
  ambiator-dry,ambiator,0x0562d4,2,-18,edit-dry \
  ambiator-dry-off,ambiator,0x0562d4,2,-100,edit-dry \
  ambiator-position,ambiator,0x0562d4,7,30,edit-dry \
  ambiator-kill-dry,ambiator,0x0562d4,2,-18,edit \
  dvr2-edit,dvr2,0x04ee94,12,9,edit \
  dvr2-wet,dvr2,0x04ee94,5,-18,edit \
  dvr2-wet-off,dvr2,0x04ee94,5,-100,edit-dry \
  dvr2-dry,dvr2,0x04ee94,3,-18,edit-dry \
  dvr2-dry-off,dvr2,0x04ee94,3,-100,edit-dry \
  dvr2-kill-dry,dvr2,0x04ee94,3,-18,edit \
  dvr2-lo-decay,dvr2,0x04ee94,12,5,edit \
  dvr2-hi-decay,dvr2,0x04ee94,13,30,edit \
  dvr2-lo-res,dvr2,0x04ee94,16,1,edit \
  dvr2-input-trans,dvr2,0x04ee94,33,1,edit \
  dvr2-trim-lo,dvr2,0x04ee94,34,0,edit \
  dvr2-to-legacy,dvr2,0x04ee94,0,0,edit \
  dvr2-from-legacy,dvr2,0x04ee94,0,1,edit,0,0 \
  dvr2-predelay,dvr2,0x04ee94,14,60,edit \
  dvr2-mod-depth,dvr2,0x04ee94,15,100,edit-dry \
  dvr2-legacy-predelay,dvr2,0x04ee94,10,2,edit,0,0 \
  nonlin2-edit,nonlin2,0x063754,3,-12,edit \
  nonlin2-edit-predelay,nonlin2,0x063754,4,125,edit-dry,4,250 \
  nonlin2-edit-time,nonlin2,0x063754,8,160,edit-dry,8,0 \
  nonlin2-wet-off,nonlin2,0x063754,3,-101,edit \
  nonlin2-dry,nonlin2,0x063754,2,-18,edit-dry \
  nonlin2-dry-off,nonlin2,0x063754,2,-100,edit-dry \
  nonlin2-kill-dry,nonlin2,0x063754,2,-18,edit \
  reverb4-edit,reverb4,0x04f094,11,-18,edit \
  reverb4-dry,reverb4,0x04f094,12,-18,edit-dry \
  reverb4-type,reverb4,0x04f094,13,5,edit \
  reverb4-type-dry,reverb4,0x04f094,13,5,edit-dry,12,-18 \
  reverb4-type-from-room,reverb4,0x04f094,13,2,edit,13,7 \
  vss3-edit,vss3,0x04f294,27,-18,edit \
  vss3-mod-wild,vss3,0x04f294,23,6,edit-dry \
  vss3-mod-smooth2,vss3,0x04f294,23,2,edit-dry \
  vss3-dry,vss3,0x04f294,51,-18,edit-dry \
  vss3-dry-off,vss3,0x04f294,51,-100,edit-dry \
  vss3-kill-dry,vss3,0x04f294,51,-18,edit \
  vss4-edit,vss4,0x0584d4,4,-18,edit \
  vss4-dry,vss4,0x0584d4,6,-18,edit-dry \
  vss4-dry-off,vss4,0x0584d4,6,-100,edit-dry \
  vss4-kill-dry,vss4,0x0584d4,6,-18,edit \
  vss4-dry-pan,vss4,0x0584d4,33,1,edit-dry \
  vss4-dry-pan-off,vss4,0x053694,33,0,edit-dry \
  vss4-dry-pan-level,vss4,0x053694,6,-18,edit-dry \
  vss4-early-start,vss4,0x053694,2,75,edit,13,40 \
  vss4-early-stop,vss4,0x053694,13,20,edit,2,40 \
  vss4-edit-location,vss4,0x053694,9,2,edit-dry \
  vss4-edit-mod-type,vss4,0x0584d4,15,0,edit-dry \
  vss4ts-edit,vss4ts,0x05ff14,6,-8,edit \
  vss4ts-wet,vss4ts,0x05ff14,38,-34,edit \
  vss4ts-dry,vss4ts,0x05ff14,19,-18,edit-dry \
  vss4ts-link,vss4ts,0x05ff14,80,1,edit \
  vss4ts-unlink,vss4ts,0x05ff14,80,0,edit-dry,80,1 \
  vss4ts-link-predelay,vss4ts,0x05ff14,3,35,edit-dry,80,1 \
  vss4ts-link-predelay-b,vss4ts,0x05ff14,23,35,edit-dry,80,1 \
  vss4ts-link-tone,vss4ts,0x05ff14,6,-12,edit-dry,80,1 \
  vss4ts-link-dry-b,vss4ts,0x05ff14,39,-21,edit-dry,80,1 \
  $(VSS4TS_TYPE_CASES)
comma := ,
AUTOMATION_NAMES := $(foreach case,$(AUTOMATION_CASES),$(firstword $(subst $(comma), ,$(case))))
PRESET_FIXTURES := $(foreach name,$(PRESET_CAPTURE_NAMES),$(addprefix $(name)-,$(PRESET_RATES))) \
  $(addsuffix -stress,$(PRESET_EFFECTS)) nonlin2-megaphone-48 dvr2-crystal-lo-res-88.2 dvr2-crystal-lo-res-96
DVR2_LEGACY_FIXTURES := $(addprefix dvr2-legacy-,$(PRESET_RATES)) dvr2-legacy-short-48
CONTROL_CASES := ambiator-joint-cold-dry,ambiator,0x0562d4,0,100,1,-10,2,-67,3,-67,4,1,5,2,6,1,7,-21 \
  vss3-decay-floor,vss3,0x04f294,4,0 vss3-early-piazza,vss3,0x04f294,31,52 \
  vss3-early-forest,vss3,0x04f294,31,53,36,2,49,1 vss3-space-sync,vss3,0x04f294,19,5,20,25,21,20,22,85 \
  vss3-unused-fields,vss3,0x04f294,18,200,35,13 \
  vss4-positions-18-30,vss4_48k,0x053694,11,18,12,30 vss4-positions-23-24,vss4_48k,0x053694,11,23,12,24 \
  vss4-positions-center-fallback,vss4_48k,0x053694,9,2,11,22,12,26 \
  dvr2-min-hi-decay,dvr2,0x04ee94,13,25 dvr2-max-predelay,dvr2,0x04ee94,14,500 \
  nonlin2-envelope-limit,nonlin2,0x063754,5,-10,6,10,7,500 \
  reverb4-decay-floor,reverb4,0x04f094,13,13,0,1 reverb4-cold-dry,reverb4,0x04f094,12,-18 \
  vss4-max-ratios,vss4_48k,0x053694,26,250,27,250,28,250,29,250,30,112,31,160,32,240 \
  vss4ts-min-ratios,vss4ts,0x05ff14,9,1,10,1,11,1,12,1,13,0,14,80,15,112,29,1,30,1,31,1,32,1,33,0,34,80,35,112 \
  vss4ts-unlinked-tone,vss4ts,0x05ff14,4,10,6,-16,18,-8,19,-12,24,-12,25,10,26,-28,27,90,38,-36,39,-40
CONTROL_FIXTURES := $(foreach case,$(CONTROL_CASES),$(firstword $(subst $(comma), ,$(case)))-48)
AUTOMATION_RATES ?= 48
AUTOMATION_OUT ?= $(FIXTURES)
INTERNAL_FIXTURES := host-math shared ambiator ambiator-design dvr2 nonlin2-kernel reverb4 reverb4_engine \
  $(addprefix dvr2-tank-,interp ramp seam seam-hires stage stage-hires) \
  vss3-shared vss3-88200-shared vss3-96000-shared vss3-tail \
  vss4-shared vss4-96k-shared vss4-96k-fir vss4-modulation vss4ts-shared vss4ts-tail

$(BUILD)/diagnostics/%.o: tests/test_%.c tests/r4k_diagnostics.h Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(STRICT) -include tests/r4k_diagnostics.h -Dmain=r4k_check_$* -MMD -MP -c $< -o $@

-include $(DIAG_OBJECTS:.o=.d)

$(PRESET_CHECK): $(BUILD)/tests/r4k_check.o $(BUILD)/tests/r4k_diagnostics.o $(DIAG_OBJECTS) $(BUILD)/libr4k.a
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS) -lm

check: check-fixture
ifeq ($(strip $(FIXTURE)),)
check: check-internals check-fixture-rejection check-rate-reset
endif

AUDIO_FIXTURES := vss4ts-signal-48
STATUS_CASES := nonlin2-status-48,nonlin2,0x063754,48 vss4ts-status-96,vss4ts,0x05ff14,96 \
  $(foreach rate,$(PRESET_RATES),ambiator-status-$(rate),ambiator,0x0562d4,$(rate),signal \
    reverb4-status-$(rate),reverb4,0x04f094,$(rate),signal)
STATUS_FIXTURES := $(foreach case,$(STATUS_CASES),$(firstword $(subst $(comma), ,$(case))))
AUTOMATION_SEQUENCES := reverb4-rapid reverb4-same-chunk vss4ts-link-sequence

check-fixture: $(PRESET_CHECK)
	@$(PRESET_CHECK) $(foreach name,$(or $(FIXTURE),$(PRESET_FIXTURES) $(AUTOMATION_NAMES) $(DVR2_LEGACY_FIXTURES) $(CONTROL_FIXTURES) $(AUDIO_FIXTURES) $(STATUS_FIXTURES) $(AUTOMATION_SEQUENCES)),"$(FIXTURES)/$(name).u24be")

benchmark: $(PRESET_CHECK)
	@$(PRESET_CHECK) --benchmark $(foreach name,$(or $(FIXTURE),$(addsuffix -$(BENCH_RATE),$(PRESET_CAPTURE_NAMES))),"$(FIXTURES)/$(name).u24be")

check-rate-reset: $(PRESET_CHECK)
	@$(PRESET_CHECK) --rate-reset $(foreach name,$(PRESET_CAPTURE_NAMES),"$(FIXTURES)/$(name)-48.u24be" "$(FIXTURES)/$(name)-96.u24be")

check-fixture-rejection: $(PRESET_CHECK)
	$(PYTHON) tests/test_fixture_rejection.py $(PRESET_CHECK) "$(FIXTURES)"

check-host: $(PRESET_CHECK)
	@set -e; for check in $(HOST_CHECKS); do $(PRESET_CHECK) --diagnostic "$$check"; done

check-internals: check-host $(PRESET_CHECK)
	@set -e; for fixture in $(or $(FIXTURE),$(INTERNAL_FIXTURES) $(PRESET_FIXTURES)); do \
		case $$fixture in \
		  host-math) $(PRESET_CHECK) --diagnostic swf "$(FIXTURES)/$$fixture.be32"; continue;; \
		  shared) check=dsp_shared;; \
		  ambiator-design) check=ambiator_design_writer;; \
		  dvr2-tank-*) check=dvr2_tank;; \
		  nonlin2-kernel) check=nonlin2;; \
		  vss3*-shared) check=vss3;; \
		  vss3-tail) check=vss3_tail;; \
		  vss4-modulation) check=vss4_modulation;; \
		  vss4-96k-fir) check=vss4_resampler;; \
		  vss4*-shared) check=vss4;; \
		  vss4ts-tail) check=vss4ts_tail;; \
		  ambiator|dvr2|reverb4|reverb4_engine) check=$$fixture;; \
		  *) check=$${fixture%%-*}_preset;; \
		esac; \
		case $$fixture in vss4-96k-shared) set -- 96;; vss4ts-shared) set -- ts;; *) set --;; esac; \
		path="$(FIXTURES)/$$fixture.u24be"; \
		test -r "$$path" || { printf 'Unknown fixture: %s\n' "$$fixture" >&2; exit 1; }; \
		$(PRESET_CHECK) --diagnostic "$$check" "$$path" "$$@"; \
	done

check-convert: $(CONVERT_TARGETS)

$(CONVERT_NATIVE): check-convert-%: $(BUILD)/test_convert_%
	@$(call convert,$*,--exhaustive)

ifeq ($(ARCH),x86_64)
check-convert-neon:
	@mkdir -p $(BUILD)
	@if command -v $(AARCH64_CC) >/dev/null 2>&1 && command -v $(QEMU_AARCH64) >/dev/null 2>&1; then \
	  $(AARCH64_CC) $(CPPFLAGS) $(CFLAGS) $(STRICT) -static -o $(BUILD)/test_convert_neon_aarch64 \
	    tests/test_convert.c src/r4k_convert.c -lm && \
	  $(QEMU_AARCH64) $(BUILD)/test_convert_neon_aarch64 --expect NEON --exhaustive; \
	else \
	  printf 'convert         SKIP  NEON: no %s or %s\n' '$(AARCH64_CC)' '$(QEMU_AARCH64)'; \
	fi

check-convert-rvv:
	@mkdir -p $(BUILD)
	@if command -v $(RISCV64_CC) >/dev/null 2>&1 && command -v $(QEMU_RISCV64) >/dev/null 2>&1; then \
	  $(RISCV64_CC) $(CPPFLAGS) $(CFLAGS) $(STRICT) -march=$(RVV_ARCH) -static \
	    -o $(BUILD)/test_convert_rvv_riscv64 tests/test_convert.c src/r4k_convert.c -lm && \
	  $(RISCV64_CC) $(CPPFLAGS) $(CFLAGS) $(STRICT) -march=$(RVV_ARCH_ZVE32F) -static \
	    -o $(BUILD)/test_convert_zve32f_riscv64 tests/test_convert.c src/r4k_convert.c -lm && \
	  $(QEMU_RISCV64) -cpu $(call RVV_CPU,128) $(BUILD)/test_convert_rvv_riscv64 \
	    --expect RVV --exhaustive && \
	  $(QEMU_RISCV64) -cpu $(call RVV_CPU,1024) $(BUILD)/test_convert_rvv_riscv64 --expect RVV && \
	  $(QEMU_RISCV64) -cpu $(RVV_CPU_ZVE32F) $(BUILD)/test_convert_zve32f_riscv64 --expect RVV; \
	else \
	  printf 'convert         SKIP  RVV: no %s or %s\n' '$(RISCV64_CC)' '$(QEMU_RISCV64)'; \
	fi
endif

STAGE_OBJECTS := $(addprefix $(BUILD)/stages/,$(addsuffix .o,dsp_shared ambiator dvr2 dvr2_tank nonlin2 reverb4 reverb4_engine vss3 vss3_tail vss4 vss4_resampler vss_checkpoint))

$(BUILD)/stages/vss_checkpoint.o: tests/r4k_record_vss_checkpoint.c tests/r4k_record_stage.h Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(STRICT) -MMD -MP -c $< -o $@

$(BUILD)/stages/%.o: tests/test_%.c tests/r4k_record_stage.h Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(STRICT) -include tests/r4k_record_stage.h \
		-DR4K_LIVE_REFERENCE -Dmain=r4k_record_$* -MMD -MP -c $< -o $@

-include $(STAGE_OBJECTS:.o=.d)

record-fixtures: extract $(BUILD)/r4k_record
	$(BUILD)/r4k_record --stage dsp_shared $(firstword $(DSP_IMAGES)) $(BUILD)/shared.u24be.tmp
	@set -e; for image in $(wordlist 2,$(words $(DSP_IMAGES)),$(DSP_IMAGES)); do \
		$(BUILD)/r4k_record --stage dsp_shared $$image $(BUILD)/shared.u24be.compare; \
		cmp $(BUILD)/shared.u24be.tmp $(BUILD)/shared.u24be.compare || { echo "Fixture differs: $$image" >&2; exit 1; }; \
	done
	$(BUILD)/r4k_record --stage ambiator $(AMB_IMAGE) $(BUILD)/ambiator.u24be.tmp
	mv $(BUILD)/shared.u24be.tmp $(BUILD)/shared.u24be
	mv $(BUILD)/ambiator.u24be.tmp $(BUILD)/ambiator.u24be
	$(BUILD)/r4k_record --stage dvr2 $(DSP_DIR)/dsp_dvr2.be24.bin $(BUILD)/dvr2.u24be.tmp
	mv $(BUILD)/dvr2.u24be.tmp $(BUILD)/dvr2.u24be
	$(BUILD)/r4k_record --stage nonlin2 $(DSP_DIR)/dsp_nonlin2.be24.bin $(BUILD)/nonlin2-kernel.u24be.tmp
	mv $(BUILD)/nonlin2-kernel.u24be.tmp $(BUILD)/nonlin2-kernel.u24be
	$(BUILD)/r4k_record --stage reverb4 $(DSP_DIR)/dsp_reverb4.be24.bin $(BUILD)/reverb4.u24be.tmp
	mv $(BUILD)/reverb4.u24be.tmp $(BUILD)/reverb4.u24be
	$(BUILD)/r4k_record --stage vss3 $(DSP_DIR)/dsp_vss3.be24.bin $(BUILD)/vss3-shared.u24be.tmp
	mv $(BUILD)/vss3-shared.u24be.tmp $(BUILD)/vss3-shared.u24be
	@set -e; for rate in 88.2 96; do \
		case $$rate in 88.2) hz=88200;; 96) hz=96000;; esac; \
		fixture=$(BUILD)/vss3-$$hz-shared.u24be; \
		snapshot=$(BUILD)/vss3-$$hz-boot.u24be; \
		$(BUILD)/r4k_record "$(WIZ)" $(DSP_DIR)/dsp_vss3.be24.bin $(word 2,$(PRESET_vss3)) $$rate \
			/dev/null --snapshot "$$snapshot" >/dev/null; \
		$(BUILD)/r4k_record --stage vss3 $(DSP_DIR)/dsp_vss3.be24.bin "$$fixture.tmp" "$$snapshot"; \
		mv "$$fixture.tmp" "$$fixture"; \
	done
	$(BUILD)/r4k_record --stage vss4 $(DSP_DIR)/dsp_vss4_48k.be24.bin $(BUILD)/vss4-shared.u24be.tmp
	mv $(BUILD)/vss4-shared.u24be.tmp $(BUILD)/vss4-shared.u24be
	$(BUILD)/r4k_record --stage vss4 $(DSP_DIR)/dsp_vss4_96k.be24.bin $(BUILD)/vss4-96k-shared.u24be.tmp 96
	mv $(BUILD)/vss4-96k-shared.u24be.tmp $(BUILD)/vss4-96k-shared.u24be
	$(BUILD)/r4k_record --stage vss4 $(DSP_DIR)/dsp_vss4ts.be24.bin $(BUILD)/vss4ts-shared.u24be.tmp ts
	mv $(BUILD)/vss4ts-shared.u24be.tmp $(BUILD)/vss4ts-shared.u24be

verify-params: extract $(BUILD)/r4k_record $(PRESET_CHECK) \
	verify-ambiator-params verify-nonlin2-params verify-reverb4-params verify-vss4ts-params
	$(PYTHON) reverse_engineering/verify_params.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" --fixtures "$(FIXTURES)"

record-params: extract $(BUILD)/r4k_record $(PRESET_CHECK) \
	record-ambiator-params record-nonlin2-params record-reverb4-params record-vss4ts-params
	$(PYTHON) reverse_engineering/verify_params.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--out "$(BUILD)" --jobs $(JOBS) --record dvr2-params.bin --record vss3-params.bin \
		--record vss4-params.bin --record vss4-long-params.bin

record-vss3-params: extract $(BUILD)/r4k_record
	$(PYTHON) reverse_engineering/verify_params.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--out "$(BUILD)" --jobs $(JOBS) --record vss3-params.bin

record-vss4ts-params: extract $(BUILD)/r4k_record
	$(PYTHON) reverse_engineering/verify_vss4ts_params.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--out "$(BUILD)" --jobs $(JOBS) --record

verify-vss4ts-params: extract $(BUILD)/r4k_record
	$(PYTHON) reverse_engineering/verify_vss4ts_params.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--fixtures "$(FIXTURES)" --jobs $(JOBS)

verify-ambiator-params: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	$(PYTHON) reverse_engineering/verify_ambiator_params.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--fixtures "$(FIXTURES)" --jobs $(JOBS)

record-ambiator-params: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	$(PYTHON) reverse_engineering/verify_ambiator_params.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--fixtures "$(BUILD)" --jobs $(JOBS) --write

record-nonlin2-params: extract $(BUILD)/r4k_record
	$(PYTHON) reverse_engineering/record_nonlin2_params.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--out "$(BUILD)" --jobs $(JOBS)

verify-nonlin2-params: extract $(BUILD)/r4k_record
	$(PYTHON) reverse_engineering/record_nonlin2_params.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--verify --fixtures "$(FIXTURES)" --jobs $(JOBS)

record-reverb4-params: extract $(BUILD)/r4k_record $(BUILD)/test_reverb4_params
	$(PYTHON) reverse_engineering/record_reverb4_params.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--out "$(BUILD)/reverb4-params.bin" --jobs $(JOBS)

verify-reverb4-params: record-reverb4-params
	cmp "$(BUILD)/reverb4-params.bin" "$(FIXTURES)/reverb4-params.bin"

SETUP_VERIFY_ARGS ?= --jobs $(JOBS)
AUDIO_COVERAGE_ARGS ?= --jobs $(JOBS)
EDIT_COVERAGE_ARGS ?= --jobs $(JOBS)

verify-status: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	@mkdir -p "$(BUILD)/status"
	@set -e; for item in $(STATUS_CASES); do \
		old_ifs=$$IFS; IFS=,; set -- $$item; IFS=$$old_ifs; \
		fixture="$(BUILD)/status/$$1.u24be"; \
		if [ "$$5" = signal ]; then capture='--audio signal 512 0'; else capture=--settled; fi; \
		$(BUILD)/r4k_record "$(WIZ)" "$(DSP_DIR)/dsp_$$2.be24.bin" "$$3" "$$4" \
			/dev/null --status $$capture "$$fixture"; \
		$(PRESET_CHECK) "$$fixture"; \
		cmp "$$fixture" "$(FIXTURES)/$$1.u24be"; \
	done

verify-edit-coverage: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	$(PYTHON) reverse_engineering/verify_edits.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--out "$(BUILD)/edit-coverage" $(EDIT_COVERAGE_ARGS)

verify-setup: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	$(PYTHON) reverse_engineering/verify_controls.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--out "$(BUILD)/setup-coverage" $(SETUP_VERIFY_ARGS)

record-panel-bounds: extract
	$(PYTHON) reverse_engineering/panel_bounds.py --wiz "$(WIZ)"

verify-panel-bounds: extract
	$(PYTHON) reverse_engineering/panel_bounds.py --wiz "$(WIZ)" --check

record-audio-coverage: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	$(PYTHON) tests/audio_coverage.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--out "$(BUILD)/audio-coverage" $(AUDIO_COVERAGE_ARGS)

.PHONY: verify-recall
verify-recall: extract $(BUILD)/r4k_record
	$(PYTHON) reverse_engineering/verify_recall.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)"

verify-vss4-startup: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	$(PYTHON) reverse_engineering/verify_presets.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" \
		--control --effect vss4 --offset 0x04ec94 --rate 88.2 --rate 96

check-live: check record-fixtures verify-swf verify-automation verify-status verify-params verify-vss4-startup verify-panel-bounds
	cmp $(BUILD)/shared.u24be $(FIXTURES)/shared.u24be
	cmp $(BUILD)/ambiator.u24be $(FIXTURES)/ambiator.u24be
	$(BUILD)/r4k_record --ambiator-design "$(WIZ)" $(AMB_IMAGE) $(FIXTURES)/ambiator-design.u24be
	cmp $(BUILD)/dvr2.u24be $(FIXTURES)/dvr2.u24be
	cmp $(BUILD)/nonlin2-kernel.u24be $(FIXTURES)/nonlin2-kernel.u24be
	@set -e; for stage in ramp interp stage stage-hires seam seam-hires; do \
		$(BUILD)/r4k_record --stage dvr2_tank $(DSP_DIR)/dsp_dvr2.be24.bin "$(FIXTURES)/dvr2-tank-$$stage.u24be"; \
	done
	cmp $(BUILD)/reverb4.u24be $(FIXTURES)/reverb4.u24be
	$(BUILD)/r4k_record --stage reverb4_engine $(DSP_DIR)/dsp_reverb4.be24.bin $(FIXTURES)/reverb4_engine.u24be
	cmp $(BUILD)/vss3-shared.u24be $(FIXTURES)/vss3-shared.u24be
	cmp $(BUILD)/vss3-88200-shared.u24be $(FIXTURES)/vss3-88200-shared.u24be
	cmp $(BUILD)/vss3-96000-shared.u24be $(FIXTURES)/vss3-96000-shared.u24be
	@set -e; for offset in 04f294 04f494 052294 0560d4; do \
		$(BUILD)/r4k_record "$(WIZ)" $(DSP_DIR)/dsp_vss3.be24.bin 0x$$offset 48 /dev/null \
			--snapshot-program "$(BUILD)/vss3-$$offset-program.be24.bin" >/dev/null; \
	done
	$(BUILD)/r4k_record --stage vss3_tail $(DSP_DIR)/dsp_vss3.be24.bin $(FIXTURES)/vss3-tail.u24be \
		$(foreach offset,04f294 04f494 052294 0560d4,$(BUILD)/vss3-$(offset)-program.be24.bin)
	cmp $(BUILD)/vss4-shared.u24be $(FIXTURES)/vss4-shared.u24be
	cmp $(BUILD)/vss4-96k-shared.u24be $(FIXTURES)/vss4-96k-shared.u24be
	cmp $(BUILD)/vss4ts-shared.u24be $(FIXTURES)/vss4ts-shared.u24be
	$(BUILD)/r4k_record --stage vss4_resampler $(DSP_DIR)/dsp_vss4_96k.be24.bin $(FIXTURES)/vss4-96k-fir.u24be
	$(BUILD)/r4k_record --stage vss_checkpoint $(DSP_DIR)/dsp_vss4_48k.be24.bin $(DSP_DIR)/dsp_vss4_96k.be24.bin $(FIXTURES)/vss4-modulation.u24be
	$(BUILD)/r4k_record --stage vss_checkpoint $(DSP_DIR)/dsp_vss4ts.be24.bin $(FIXTURES)/vss4ts-tail.u24be
	@mkdir -p $(BUILD)/live-presets
	$(MAKE) $(PRESET_RECORD_TARGETS) record-preset-stress record-dvr2-legacy record-controls \
		FIXTURES=$(abspath $(BUILD))/live-presets
	@set -e; for prefix in $(PRESET_CAPTURE_NAMES); do \
		for rate in $(PRESET_RATES); do \
			fixture=$$prefix-$$rate.u24be; \
			cmp $(BUILD)/live-presets/$$fixture $(FIXTURES)/$$fixture; \
		done; \
	done; \
	for algorithm in $(PRESET_EFFECTS); do \
		fixture=$$algorithm-stress.u24be; \
		cmp $(BUILD)/live-presets/$$fixture $(FIXTURES)/$$fixture; \
	done
	@set -e; for name in $(DVR2_LEGACY_FIXTURES) $(CONTROL_FIXTURES) nonlin2-megaphone-48; do \
		cmp "$(BUILD)/live-presets/$$name.u24be" "$(FIXTURES)/$$name.u24be"; \
	done

$(BUILD)/r4k_record: tests/r4k_record.c tests/r4k_preset_io.h tests/r4k_record_stage.h $(DSP_HARNESS) \
	$(wildcard reverse_engineering/harness/*.h src/*.h) $(STAGE_OBJECTS) $(BUILD)/libr4k.a $(H8_ARCHIVES)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(H8_INCLUDES) $(CFLAGS) $(STRICT) $(LDFLAGS) -o $@.tmp $(filter %.c %.o %.a,$^) $(DSP_LIBS) -lz -lzstd
	mv $@.tmp $@

reference-ambiator: extract $(BUILD)/r4k_record
	$(BUILD)/r4k_record "$(WIZ)" $(AMB_IMAGE) $(BOX_OFFSET) 48 $(BUILD)/ambiator-writes.csv >$(BUILD)/ambiator-impulse.csv

reference-preset: extract $(BUILD)/r4k_record
	$(BUILD)/r4k_record "$(WIZ)" $(PRESET_IMAGE) $(PRESET_OFFSET) $(PRESET_RATE) $(BUILD)/preset-writes.csv >$(BUILD)/preset-impulse.csv

reference-presets: extract $(BUILD)/r4k_record
	@set -e; printf '%s\n' 'ambiator $(BOX_OFFSET) 48' 'dvr2 0x04ee94 48' 'nonlin2 0x063754 48' \
		'reverb4 0x04f094 48' 'vss3 0x04f294 48' 'vss4_48k 0x04ec94 48' \
		'vss4_96k 0x04ec94 96' 'vss4ts 0x05ff14 48' | while read -r image offset rate; do \
		printf '%s: ' "$$image" >&2; \
		$(BUILD)/r4k_record "$(WIZ)" $(DSP_DIR)/dsp_$$image.be24.bin $$offset $$rate \
			$(BUILD)/$$image-writes.csv --snapshot $(BUILD)/$$image-state.u24be >$(BUILD)/$$image-impulse.csv; \
	done

$(PRESET_RECORD_TARGETS): record-%-preset: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	@set -e; for rate in $(PRESET_RATES) $(if $(filter nonlin2,$*),megaphone); do \
		image=$*; name=$(firstword $(PRESET_$*)); offset=$(word 2,$(PRESET_$*)); \
		case "$* $$rate" in \
		  'dvr2 88.2'|'dvr2 96') offset=0x05c914;; \
		  'nonlin2 megaphone') rate=48; name=nonlin2-megaphone; offset=0x065554;; \
		  'vss4 44.1'|'vss4 48') image=vss4_48k;; \
		  'vss4 88.2'|'vss4 96') image=vss4_96k;; \
		esac; \
		fixture="$(FIXTURES)/$$name-$$rate.u24be"; \
		$(BUILD)/r4k_record "$(WIZ)" "$(DSP_DIR)/dsp_$$image.be24.bin" "$$offset" $$rate \
			/dev/null --settled "$$fixture.tmp"; \
		$(PRESET_CHECK) "$$fixture.tmp"; \
		mv "$$fixture.tmp" "$$fixture"; \
	done

record-preset-stress: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	@set -e; for item in ambiator,ambiator,$(BOX_OFFSET) dvr2,dvr2,0x05e514 \
		nonlin2,nonlin2,$(word 2,$(PRESET_nonlin2)) reverb4,reverb4,$(word 2,$(PRESET_reverb4)) \
		vss3,vss3,0x05e114 vss4,vss4_48k,$(word 2,$(PRESET_vss4)) vss4ts,vss4ts,$(word 2,$(PRESET_vss4ts)); do \
		algorithm=$${item%%,*}; image=$${item#*,}; image=$${image%%,*}; preset=$${item##*,}; \
		fixture=$(FIXTURES)/$$algorithm-stress.u24be; \
		$(BUILD)/r4k_record "$(WIZ)" $(DSP_DIR)/dsp_$$image.be24.bin $$preset 48 \
			/dev/null --stress "$$fixture.tmp"; \
		$(PRESET_CHECK) "$$fixture.tmp"; \
		mv "$$fixture.tmp" "$$fixture"; \
	done

record-dvr2-legacy: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	@set -e; for rate in $(PRESET_RATES); do \
		fixture="$(FIXTURES)/dvr2-legacy-$$rate.u24be"; \
		$(BUILD)/r4k_record "$(WIZ)" "$(DSP_DIR)/dsp_dvr2.be24.bin" 0x04ee94 "$$rate" \
			/dev/null --stress "$$fixture.tmp" --set 0 0; \
		$(PRESET_CHECK) "$$fixture.tmp"; \
		mv "$$fixture.tmp" "$$fixture"; \
	done; \
	fixture="$(FIXTURES)/dvr2-legacy-short-48.u24be"; \
	$(BUILD)/r4k_record "$(WIZ)" "$(DSP_DIR)/dsp_dvr2.be24.bin" 0x04ee94 48 \
		/dev/null --stress "$$fixture.tmp" --set 0 0 --set 7 0; \
	$(PRESET_CHECK) "$$fixture.tmp"; \
	mv "$$fixture.tmp" "$$fixture"

.PHONY: record-dvr2-lo-res
record-dvr2-lo-res: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	@set -e; for rate in 88.2 96; do \
		fixture="$(FIXTURES)/dvr2-crystal-lo-res-$$rate.u24be"; \
		$(BUILD)/r4k_record "$(WIZ)" "$(DSP_DIR)/dsp_dvr2.be24.bin" 0x04ee94 $$rate \
			/dev/null --stress "$$fixture.tmp" --set 16 1; \
		$(PRESET_CHECK) "$$fixture.tmp"; \
		mv "$$fixture.tmp" "$$fixture"; \
	done

record-controls: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	@set -e; for item in $(CONTROL_CASES); do \
		old_ifs=$$IFS; IFS=,; set -- $$item; IFS=$$old_ifs; \
		fixture="$(FIXTURES)/$$1-48.u24be"; image=$$2; offset=$$3; \
		case $$1 in *-cold-dry) words=--dry;; *) words=;; esac; shift 3; \
		while [ "$$#" -ge 2 ]; do words="$$words --set $$1 $$2"; shift 2; done; \
		$(BUILD)/r4k_record "$(WIZ)" "$(DSP_DIR)/dsp_$$image.be24.bin" "$$offset" 48 \
			/dev/null --stress "$$fixture.tmp" $$words; \
		$(PRESET_CHECK) "$$fixture.tmp"; \
		mv "$$fixture.tmp" "$$fixture"; \
	done

record-automation: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	@mkdir -p "$(AUTOMATION_OUT)"
	@set -e; for item in $(AUTOMATION_CASES); do \
		old_ifs=$$IFS; IFS=,; set -- $$item; IFS=$$old_ifs; \
		for rate in $(AUTOMATION_RATES); do \
			image=$$2; name=$$1; \
			case "$$image $$rate" in \
			  'vss4 44.1'|'vss4 48') image=vss4_48k;; \
			  'vss4 88.2'|'vss4 96') image=vss4_96k;; \
			esac; \
			if [ "$$rate" != 48 ]; then name=$$name-$$rate; fi; \
			fixture="$(AUTOMATION_OUT)/$$name.u24be"; \
			$(BUILD)/r4k_record "$(WIZ)" "$(DSP_DIR)/dsp_$$image.be24.bin" "$$3" "$$rate" \
				/dev/null --$$6 "$$4" "$$5" "$$fixture.tmp" $${7:+--set "$$7" "$$8"}; \
			$(PRESET_CHECK) "$$fixture.tmp"; \
			mv "$$fixture.tmp" "$$fixture"; \
		done; \
	done
	@set -e; for rate in $(AUTOMATION_RATES); do \
		suffix=; if [ "$$rate" != 48 ]; then suffix=-$$rate; fi; \
		rapid="$(AUTOMATION_OUT)/reverb4-rapid$$suffix.u24be"; \
		chunk="$(AUTOMATION_OUT)/reverb4-same-chunk$$suffix.u24be"; \
		linked="$(AUTOMATION_OUT)/vss4ts-link-sequence$$suffix.u24be"; \
		$(BUILD)/r4k_record "$(WIZ)" "$(DSP_DIR)/dsp_reverb4.be24.bin" 0x04f094 "$$rate" /dev/null \
			--edit-at 1024 0 100 --edit-at 1088 1 40 --edit-at 1152 2 20 --edit-at 1216 3 10 \
			--edit-at 1280 4 -20 --edit-at 1344 5 5 --edit-at 1408 6 10 --edit-at 1472 7 2 \
			--edit-at 1536 8 10 --edit-at 1600 9 10 "$$rapid.tmp"; \
		$(BUILD)/r4k_record "$(WIZ)" "$(DSP_DIR)/dsp_reverb4.be24.bin" 0x04f094 "$$rate" /dev/null \
			--edit-at 1024 0 100 --edit-at 1025 1 40 --edit-at 1026 2 20 --edit-at 1027 3 10 \
			--edit-at 1028 4 -20 --edit-at 1029 5 5 --edit-at 1030 6 10 --edit-at 1031 7 2 \
			--edit-at 1031 11 -18 "$$chunk.tmp"; \
		$(BUILD)/r4k_record "$(WIZ)" "$(DSP_DIR)/dsp_vss4ts.be24.bin" 0x05ff14 "$$rate" /dev/null \
			--edit-at 1024 80 1 --edit-at 1088 2 200 --edit-at 1152 3 30 --edit-at 1216 18 -12 \
			--edit-at 1280 80 0 --edit-at 1344 22 100 "$$linked.tmp"; \
		$(PRESET_CHECK) "$$rapid.tmp" "$$chunk.tmp" "$$linked.tmp"; \
		mv "$$rapid.tmp" "$$rapid"; mv "$$chunk.tmp" "$$chunk"; mv "$$linked.tmp" "$$linked"; \
	done

verify-automation: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	$(MAKE) record-automation AUTOMATION_OUT="$(BUILD)/automation" AUTOMATION_RATES=48
	@set -e; for name in $(AUTOMATION_NAMES) $(AUTOMATION_SEQUENCES); do \
		cmp "$(BUILD)/automation/$$name.u24be" "$(FIXTURES)/$$name.u24be"; \
	done

verify-factory-presets: extract $(BUILD)/r4k_record
	$(PYTHON) reverse_engineering/verify_presets.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" --capture-only

verify-all-presets: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	$(PYTHON) reverse_engineering/verify_presets.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" $(PRESET_VERIFY_ARGS)

verify-vss4ts-types: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	$(PYTHON) reverse_engineering/verify_vss4ts_types.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" --jobs $(JOBS)

export-presets: $(WIZ)
	$(PYTHON) reverse_engineering/export_presets.py --wiz "$(WIZ)"

verify-export-presets: $(WIZ)
	$(PYTHON) reverse_engineering/export_presets.py --wiz "$(WIZ)" --check

$(PRESET_VERIFY_TARGETS): verify-%-presets: extract $(BUILD)/r4k_record $(PRESET_CHECK)
	$(PYTHON) reverse_engineering/verify_presets.py --build "$(BUILD)" --wiz "$(WIZ)" --firmware "$(DSP_DIR)" --effect $* $(PRESET_VERIFY_ARGS)

check-swf: $(PRESET_CHECK)
	$(PRESET_CHECK) --diagnostic swf $(FIXTURES)/host-math.be32

verify-swf: extract $(BUILD)/r4k_record check-swf
	$(BUILD)/r4k_record --swf "$(WIZ)" $(FIXTURES)/host-math.be32

format:
	$(CLANG_FORMAT) -i $(C_FILES) $(HEADERS)
	ruff format reverse_engineering tests/test_fixture_rejection.py tests/audio_coverage.py

static-check: static-format static-cppcheck static-clang static-gcc
	ruff check reverse_engineering tests/test_fixture_rejection.py tests/audio_coverage.py
	ruff format --check reverse_engineering tests/test_fixture_rejection.py tests/audio_coverage.py

static-format:
	@$(CLANG_FORMAT) --dry-run --Werror $(C_FILES) $(HEADERS)

# cppcheck 2.22 has no c17; C17 adds no rule cppcheck models, so c11 is the
# closest standard it accepts.
static-cppcheck:
	@$(CPPCHECK) --enable=warning,style,performance,portability \
	  --inline-suppr --error-exitcode=1 --suppress=missingIncludeSystem --quiet \
	  --std=c11 -j $(JOBS) $(CPPFLAGS) $(C_FILES)

# $(call clang_check,<flags>,<file>): clang --analyze silences ordinary warnings, so they get
# their own pass.
clang_check = $(CLANG) $(STRICT) $(CPPFLAGS) $1 -fsyntax-only $2 && \
              $(CLANG) --analyze -Xclang -analyzer-werror -Xclang -analyzer-output=text \
                -o /dev/null -std=c17 $(CPPFLAGS) $1 $2

# $(call gcc_check,<compiler>,<flags>,<file>): the flow warnings need -O2; the analyzer sees
# most at -O0, before the optimizer deletes code.
gcc_check = $1 $(STRICT) -O2 $(CPPFLAGS) $2 -c $3 -o /dev/null && \
            $1 $(STRICT) -O0 -fanalyzer $(CPPFLAGS) $2 -c $3 -o /dev/null

static-clang:
	@printf '%s\n' $(NATIVE_C_FILES) | xargs -P $(JOBS) -n 1 sh -c '$(call clang_check,,"$$0")'
	@if [ -d $(H8_BUILD)/sim ]; then \
	  for file in $(H8_C_FILES); do $(call clang_check,$(H8_INCLUDES),$$file) || exit 1; done; \
	else \
	  echo 'SKIP static-clang $(H8_C_FILES): no H8 simulator build in $(H8_ROOT)'; \
	fi
ifeq ($(ARCH),x86_64)
	@for flags in -DR4K_NO_SIMD -march=x86-64-v3 -march=x86-64-v4; do \
	  $(call clang_check,$$flags,src/r4k_convert.c) || exit 1; \
	done
	@if [ -d $(AARCH64_SYSROOT) ]; then \
	  $(call clang_check,--target=aarch64-linux-gnu --sysroot=$(AARCH64_SYSROOT),src/r4k_convert.c); \
	else \
	  echo 'SKIP static-clang NEON path: no $(AARCH64_SYSROOT)'; \
	fi
	@if [ -d $(RISCV64_SYSROOT) ]; then \
	  for arch in $(RVV_ARCH) $(RVV_ARCH_ZVE32F); do \
	    $(call clang_check,--target=riscv64-linux-gnu -march=$$arch --sysroot=$(RISCV64_SYSROOT),src/r4k_convert.c) || exit 1; \
	  done; \
	else \
	  echo 'SKIP static-clang RVV path: no $(RISCV64_SYSROOT)'; \
	fi
else
	@echo 'SKIP static-clang: the other conversion paths are checked on x86-64 only'
endif
	@echo 'static-clang: $(words $(NATIVE_C_FILES)) files clean'

static-gcc:
	@printf '%s\n' $(NATIVE_C_FILES) | xargs -P $(JOBS) -n 1 sh -c '$(call gcc_check,$(GCC),,"$$0")'
	@if [ -d $(H8_BUILD)/sim ]; then \
	  for file in $(H8_C_FILES); do $(call gcc_check,$(GCC),$(H8_INCLUDES),$$file) || exit 1; done; \
	else \
	  echo 'SKIP static-gcc $(H8_C_FILES): no H8 simulator build in $(H8_ROOT)'; \
	fi
ifeq ($(ARCH),x86_64)
	@for flags in -DR4K_NO_SIMD -march=x86-64-v3 -march=x86-64-v4; do \
	  $(call gcc_check,$(GCC),$$flags,src/r4k_convert.c) || exit 1; \
	done
	@if command -v $(AARCH64_CC) >/dev/null 2>&1; then \
	  $(call gcc_check,$(AARCH64_CC),,src/r4k_convert.c); \
	else \
	  echo 'SKIP static-gcc NEON path: no $(AARCH64_CC)'; \
	fi
	@if command -v $(RISCV64_CC) >/dev/null 2>&1; then \
	  for arch in $(RVV_ARCH) $(RVV_ARCH_ZVE32F); do \
	    $(call gcc_check,$(RISCV64_CC),-march=$$arch,src/r4k_convert.c) || exit 1; \
	  done; \
	else \
	  echo 'SKIP static-gcc RVV path: no $(RISCV64_CC)'; \
	fi
else
	@echo 'SKIP static-gcc: the other conversion paths are checked on x86-64 only'
endif
	@echo 'static-gcc: $(words $(NATIVE_C_FILES)) files clean'

SANITIZE_FLAGS := -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
                  -fno-omit-frame-pointer

sanitize: sanitize-gcc sanitize-clang

sanitize-gcc:
	@$(MAKE) --no-print-directory BUILD=build/sanitize-gcc CC='$(GCC)' \
	  CFLAGS='$(SANITIZE_FLAGS)' exercise

sanitize-clang:
	@$(MAKE) --no-print-directory BUILD=build/sanitize-clang CC='$(CLANG)' \
	  CFLAGS='$(SANITIZE_FLAGS)' exercise

exercise: check $(CONVERT_BINS)
	@$(foreach v,$(CONVERT_VARIANTS),$(call convert,$(v),) &&) true

# gcov runs inside build/coverage, so the sources are recorded by absolute path.
# Each converter test compiles its own r4k_convert.c, and all of them count.
coverage:
	@rm -rf build/coverage
	@$(MAKE) --no-print-directory BUILD=build/coverage \
	  CFLAGS='-O0 -g --coverage -fprofile-abs-path' exercise
	@cd build/coverage && gcov -b src/*.gcda test_convert_*-r4k_convert.gcda 2>/dev/null | \
	  awk -v prefix='$(CURDIR)/src/' '/^File / { path = substr($$2, 2, length($$2) - 2); next } \
	    /^Lines executed:/ { lines = substr($$0, 16); wanted = (index(path, prefix) == 1); next } \
	    /^Branches executed:/ { branches = substr($$0, 19); next } \
	    /^No branches/ { branches = "none"; next } \
	    /^Calls executed:|^No calls/ { if (wanted) { name = path; sub(/.*\//, "", name); \
	    if (!(name in seen)) { seen[name] = 1; \
	    printf "%-28s lines %-18s branches %s\n", name, lines, branches } } \
	    wanted = 0; next }'

clean:
	rm -rf build
