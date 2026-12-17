# Standalone harness cores: the extracted ES5510 and the HD6303R host layer with
# its board bus. Build products stay under the repository's build directory;
# nothing here joins the native library build.

CXX ?= g++
CXXFLAGS ?= -std=c++23 -O1 -g
SANITIZERS := -fsanitize=address,undefined -fno-omit-frame-pointer
INCLUDES := -Imame -Imame/shim

OUT ?= ../../build/harness

# The parameter VM helpers are native library sources: they are compiled as C
# with the library's own warning set and linked into the oracle check, which is
# the only caller that needs them here.
CC ?= cc
PARAM_STRICT := -std=c17 -Wall -Wextra -Werror -Wpedantic -Wconversion -Wsign-conversion
PARAM_INCLUDES := -I../../src
PARAM_OBJECTS := $(OUT)/param_check.o $(OUT)/dp4_param.o $(OUT)/dp4_param_tables.o
PARAM_OPS1_OBJECTS := $(OUT)/param_check_ops1.o $(OUT)/dp4_param_ops1.o \
                      $(OUT)/dp4_param_tables_ops1.o
# Group 3's oracle check holds its own sources to the library's full warning set and
# keeps its products in a private OUT, so it never shares objects with the checks
# above.
PARAM3_STRICT := -std=c17 -Wall -Wextra -Werror -Wpedantic -Wformat=2 -Wshadow -Wundef \
                 -Wcast-qual -Wpointer-arith -Wwrite-strings -Wstrict-prototypes \
                 -Wold-style-definition -Wmissing-prototypes -Wredundant-decls \
                 -Wdouble-promotion -Wvla -Wswitch-enum -Wconversion -Wsign-conversion
PARAM3_OUT ?= ../../build/harness-ops3
PARAM3_CLANG_OUT ?= ../../build/harness-ops3-clang
PARAM3_OBJECTS := $(OUT)/param_check_ops3.o $(OUT)/dp4_param_ops3.o \
                  $(OUT)/dp4_param_tables_ops3.o $(OUT)/dp4_param.o $(OUT)/dp4_param_tables.o

WARNINGS := -Wall -Wextra -Wpedantic -Werror
# The extracted MAME translation units keep MAME's own baseline: upstream builds
# with -Wall and -Wno-sign-compare, so an unused host_r() argument and the
# RAM-clear sign comparison are expected there and are not patched locally.
WARNINGS_MAME := $(WARNINGS) -Wno-unused-parameter -Wno-sign-compare
# The recorder's C side is the test framework's own headers and sources.
RECORDER_INCLUDES := -I../../src -I../../tests $(INCLUDES)

ES5510_OBJECTS := $(OUT)/es5510.o $(OUT)/es5510d.o
M6800_OBJECTS := $(OUT)/m6801.o $(OUT)/m6800.o $(OUT)/6800dasm.o
BOARD_OBJECTS := $(OUT)/hd6303_board.o $(OUT)/esp_stream.o
CHECKS := $(OUT)/es5510_check $(OUT)/hd6303_check $(OUT)/param_check $(OUT)/param_check_ops1
TOOLS := $(OUT)/hd6303_trace

.PHONY: all check check-with param-check-ops1 clean

all: $(CHECKS) $(TOOLS)

# Both cores are checked with the default compiler, and with clang++ when the
# container has it, so a GCC-only or Clang-only diagnostic cannot hide.
check:
	@$(MAKE) --no-print-directory check-with CXX=$(CXX) OUT=../../build/harness
	@if command -v clang++ >/dev/null 2>&1; then \
	  $(MAKE) --no-print-directory check-with CXX=clang++ CC=clang OUT=../../build/harness-clang; \
	else \
	  echo 'SKIP the clang++ run: clang++ is not installed'; \
	fi

check-with: $(CHECKS)
	@echo "# $(CXX)"
	@$(OUT)/es5510_check
	@$(OUT)/hd6303_check
	@$(OUT)/param_check
	@$(OUT)/param_check_ops1

param-check-ops1: $(OUT)/param_check_ops1
	@$(OUT)/param_check_ops1

$(OUT)/es5510_check: $(OUT)/es5510_check.o $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/hd6303_check: $(OUT)/hd6303_check.o $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/hd6303_trace: $(OUT)/hd6303_trace.o $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/param_check: $(PARAM_OBJECTS) $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/param_check_ops1: $(PARAM_OPS1_OBJECTS) $(OUT)/dp4_param.o $(OUT)/dp4_param_tables.o \
                         $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/es5510_check.o: es5510_check.cpp | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/hd6303_check.o: hd6303_check.cpp hd6303_board.h esp_stream.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/hd6303_trace.o: hd6303_trace.cpp hd6303_board.h esp_stream.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/hd6303_board.o: hd6303_board.cpp hd6303_board.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/param_check.o: param_check.cpp hd6303_board.h ../../src/dp4_param.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/dp4_param.o: ../../src/dp4_param.c ../../src/dp4_param.h | $(OUT)
	$(CC) $(PARAM_STRICT) $(SANITIZERS) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/dp4_param_tables.o: ../../src/dp4_param_tables.c ../../src/dp4_param.h | $(OUT)
	$(CC) $(PARAM_STRICT) $(SANITIZERS) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/param_check_ops1.o: param_check_ops1.cpp hd6303_board.h ../../src/dp4_param_ops1.h \
                           ../../src/dp4_param.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/dp4_param_ops1.o: ../../src/dp4_param_ops1.c ../../src/dp4_param_ops1.h | $(OUT)
	$(CC) $(PARAM_STRICT) $(SANITIZERS) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/dp4_param_tables_ops1.o: ../../src/dp4_param_tables_ops1.c ../../src/dp4_param_ops1.h | $(OUT)
	$(CC) $(PARAM_STRICT) $(SANITIZERS) $(PARAM_INCLUDES) -c $< -o $@

.PHONY: param3-check param3-check-with param3-clean

param3-check:
	@$(MAKE) --no-print-directory param3-check-with CXX=$(CXX) CC=$(CC) OUT=$(PARAM3_OUT)
	@if command -v clang++ >/dev/null 2>&1; then \
	  $(MAKE) --no-print-directory param3-check-with CXX=clang++ CC=clang OUT=$(PARAM3_CLANG_OUT); \
	else \
	  echo 'SKIP the clang++ run: clang++ is not installed'; \
	fi

param3-check-with: $(OUT)/param_check_ops3
	@echo "# $(CXX) group 3"
	@$(OUT)/param_check_ops3

$(OUT)/param_check_ops3: $(PARAM3_OBJECTS) $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/param_check_ops3.o: param_check_ops3.cpp hd6303_board.h ../../src/dp4_param_ops3.h \
                           ../../src/dp4_param.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/dp4_param_ops3.o: ../../src/dp4_param_ops3.c ../../src/dp4_param_ops3.h | $(OUT)
	$(CC) $(PARAM3_STRICT) $(SANITIZERS) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/dp4_param_tables_ops3.o: ../../src/dp4_param_tables_ops3.c ../../src/dp4_param_ops3.h | $(OUT)
	$(CC) $(PARAM3_STRICT) $(SANITIZERS) $(PARAM_INCLUDES) -c $< -o $@

param3-clean:
	rm -rf $(PARAM3_OUT) $(PARAM3_CLANG_OUT)

# Group 2's oracle check holds its own sources to the library's full warning set
# and keeps its products in a private OUT, so it never shares objects with the
# checks above.
PARAM2_STRICT := -std=c17 -Wall -Wextra -Werror -Wpedantic -Wformat=2 -Wshadow -Wundef \
                 -Wcast-qual -Wpointer-arith -Wwrite-strings -Wstrict-prototypes \
                 -Wold-style-definition -Wmissing-prototypes -Wredundant-decls \
                 -Wdouble-promotion -Wvla -Wswitch-enum -Wconversion -Wsign-conversion
PARAM2_OUT ?= ../../build/harness-ops2
PARAM2_CLANG_OUT ?= ../../build/harness-ops2-clang
PARAM2_OBJECTS := $(OUT)/param_check_ops2.o $(OUT)/dp4_param_ops2.o \
                  $(OUT)/dp4_param_tables_ops2.o $(OUT)/dp4_param.o $(OUT)/dp4_param_tables.o

.PHONY: param2-check param2-check-with param2-clean

param2-check:
	@$(MAKE) --no-print-directory param2-check-with CXX=$(CXX) CC=$(CC) OUT=$(PARAM2_OUT)
	@if command -v clang++ >/dev/null 2>&1; then \
	  $(MAKE) --no-print-directory param2-check-with CXX=clang++ CC=clang OUT=$(PARAM2_CLANG_OUT); \
	else \
	  echo 'SKIP the clang++ run: clang++ is not installed'; \
	fi

param2-check-with: $(OUT)/param_check_ops2
	@echo "# $(CXX) group 2"
	@$(OUT)/param_check_ops2

$(OUT)/param_check_ops2: $(PARAM2_OBJECTS) $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/param_check_ops2.o: param_check_ops2.cpp hd6303_board.h ../../src/dp4_param_ops2.h \
                           ../../src/dp4_param.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/dp4_param_ops2.o: ../../src/dp4_param_ops2.c ../../src/dp4_param_ops2.h | $(OUT)
	$(CC) $(PARAM2_STRICT) $(SANITIZERS) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/dp4_param_tables_ops2.o: ../../src/dp4_param_tables_ops2.c ../../src/dp4_param_ops2.h | $(OUT)
	$(CC) $(PARAM2_STRICT) $(SANITIZERS) $(PARAM_INCLUDES) -c $< -o $@

param2-clean:
	rm -rf $(PARAM2_OUT) $(PARAM2_CLANG_OUT)

# Group 4 (op $02's bank 9 host routines) keeps to the same rule: its own sources
# on the library's full warning set, its products in a private OUT.
PARAM4_STRICT := -std=c17 -Wall -Wextra -Werror -Wpedantic -Wformat=2 -Wshadow -Wundef \
                 -Wcast-qual -Wpointer-arith -Wwrite-strings -Wstrict-prototypes \
                 -Wold-style-definition -Wmissing-prototypes -Wredundant-decls \
                 -Wdouble-promotion -Wvla -Wswitch-enum -Wconversion -Wsign-conversion
PARAM4_OUT ?= ../../build/harness-ops4
PARAM4_CLANG_OUT ?= ../../build/harness-ops4-clang
PARAM4_OBJECTS := $(OUT)/param_check_ops4.o $(OUT)/dp4_param_ops4.o \
                  $(OUT)/dp4_param_tables_ops4.o

.PHONY: param4-check param4-check-with param4-clean

param4-check:
	@$(MAKE) --no-print-directory param4-check-with CXX=$(CXX) CC=$(CC) OUT=$(PARAM4_OUT)
	@if command -v clang++ >/dev/null 2>&1; then \
	  $(MAKE) --no-print-directory param4-check-with CXX=clang++ CC=clang OUT=$(PARAM4_CLANG_OUT); \
	else \
	  echo 'SKIP the clang++ run: clang++ is not installed'; \
	fi

param4-check-with: $(OUT)/param_check_ops4
	@echo "# $(CXX) group 4"
	@$(OUT)/param_check_ops4

$(OUT)/param_check_ops4: $(PARAM4_OBJECTS) $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/param_check_ops4.o: param_check_ops4.cpp hd6303_board.h ../../src/dp4_param_ops4.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/dp4_param_ops4.o: ../../src/dp4_param_ops4.c ../../src/dp4_param_ops4.h | $(OUT)
	$(CC) $(PARAM4_STRICT) $(SANITIZERS) $(PARAM_INCLUDES) -c $< -o $@

$(OUT)/dp4_param_tables_ops4.o: ../../src/dp4_param_tables_ops4.c ../../src/dp4_param_ops4.h | $(OUT)
	$(CC) $(PARAM4_STRICT) $(SANITIZERS) $(PARAM_INCLUDES) -c $< -o $@

param4-clean:
	rm -rf $(PARAM4_OUT) $(PARAM4_CLANG_OUT)

$(OUT)/esp_stream.o: esp_stream.cpp esp_stream.h hd6303_board.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/es5510.o: mame/es5510.cpp | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS_MAME) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/es5510d.o: mame/es5510d.cpp | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS_MAME) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/m6800.o: mame/m6800.cpp mame/m6800.h mame/6800ops.hxx | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS_MAME) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/m6801.o: mame/m6801.cpp mame/m6801.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS_MAME) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/6800dasm.o: mame/6800dasm.cpp | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS_MAME) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT):
	mkdir -p $(OUT)

clean:
	rm -rf ../../build/harness ../../build/harness-clang

# ======================> unidasm
# The workspace generators list firmware with MAME's unidasm; this is the same
# front end over the two extracted disassemblers, so a checkout needs no MAME
# tree. It is an analysis tool, not a checked core: no sanitizers, and objects of
# its own, since the sanitized ones the checks link must not mix with an
# uninstrumented binary.

UNIDASM_OBJ ?= $(OUT)/unidasm-obj
LOCAL_UNIDASM ?= $(OUT)/unidasm
UNIDASM_OBJECTS := $(UNIDASM_OBJ)/unidasm.o $(UNIDASM_OBJ)/6800dasm.o $(UNIDASM_OBJ)/es5510d.o

.PHONY: unidasm

unidasm: $(LOCAL_UNIDASM)
	@echo "unidasm: $(LOCAL_UNIDASM)"

$(LOCAL_UNIDASM): $(UNIDASM_OBJECTS)
	$(CXX) $(CXXFLAGS) -o $@ $^

$(UNIDASM_OBJ)/unidasm.o: unidasm.cpp mame/6800dasm.h mame/es5510d.h mame/shim/emu.h | $(UNIDASM_OBJ)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(INCLUDES) -c $< -o $@

$(UNIDASM_OBJ)/6800dasm.o: mame/6800dasm.cpp mame/6800dasm.h mame/6800ops.hxx | $(UNIDASM_OBJ)
	$(CXX) $(CXXFLAGS) $(WARNINGS_MAME) $(INCLUDES) -c $< -o $@

$(UNIDASM_OBJ)/es5510d.o: mame/es5510d.cpp mame/es5510d.h | $(UNIDASM_OBJ)
	$(CXX) $(CXXFLAGS) $(WARNINGS_MAME) $(INCLUDES) -c $< -o $@

$(UNIDASM_OBJ):
	mkdir -p $@

# --- ES5510 program lifter -------------------------------------------------
# ../esp2c.py lifts the canonical instruction images and a batch of random
# programs into straight-line C; lift_check runs every one of them against the
# extracted core. The generated sources are shared by both compiler runs, the
# objects are not.

PYTHON ?= python3
LIFT_SCRIPT := ../esp2c.py
LIFT_GEN ?= ../../build/lift
LIFT_OBJ ?= $(OUT)/lift
# Keep random batches small enough to compile with the caller's jobserver.
LIFT_GROUPS ?= 96
LIFT_RANDOM ?= 2000
LIFT_BIASED ?= 1000
LIFT_SEED ?= 20240601
LIFT_IMAGES := $(filter-out %.stream.bin,$(wildcard ../firmware/esp/alg*.bin))

# Preset 82 class 0 loads algorithm 48. The rest dump captures its loaded program
# and GPRs, which can differ from the canonical image.
LIFT_REST_ALG ?= 48
LIFT_REST ?= $(LIFT_GEN)/rest_alg$(LIFT_REST_ALG).json
LIFT_REST_ARGS := $(if $(LIFT_IMAGES),--rest alg$(LIFT_REST_ALG):$(LIFT_REST))

# The generated code is straight-line integer arithmetic on masked indices, so it
# builds to the library's own warning set but not under the sanitizers: those
# cover lift_check.cpp, and instrumenting three million generated lines costs
# more build time than the check itself.
LIFT_STRICT := -std=c17 -Wall -Wextra -Werror -Wpedantic -Wformat=2 -Wshadow -Wundef \
               -Wcast-qual -Wpointer-arith -Wwrite-strings -Wstrict-prototypes \
               -Wold-style-definition -Wmissing-prototypes -Wredundant-decls \
               -Wdouble-promotion -Wvla -Wswitch-enum -Wconversion -Wsign-conversion

# Including cases.mk unconditionally would regenerate the pool for unrelated goals.
ifneq ($(filter lift-check-with %/lift_check,$(MAKECMDGOALS)),)
include $(LIFT_GEN)/cases.mk
endif

LIFT_OBJECTS := $(patsubst $(LIFT_GEN)/%.c,$(LIFT_OBJ)/%.o,$(LIFT_GEN_SOURCES))

$(LIFT_GEN)/rest_alg$(LIFT_REST_ALG).json: $(OUT)/dp4_rest_dump
	@mkdir -p $(dir $@)
	$(OUT)/dp4_rest_dump 82 0 --firmware ../firmware --algorithm $(LIFT_REST_ALG) > $@

# The generator writes its slot comments from $(LOCAL_UNIDASM), which is order-only:
# a rebuild of the tool must not re-run the generator.
$(LIFT_GEN)/cases.mk: $(LIFT_SCRIPT) Makefile $(LIFT_IMAGES) $(if $(LIFT_IMAGES),$(LIFT_REST)) | $(LOCAL_UNIDASM)
	@mkdir -p $(LIFT_GEN)
	$(PYTHON) $(LIFT_SCRIPT) --pool $(LIFT_GEN) --groups $(LIFT_GROUPS) \
	  --random $(LIFT_RANDOM) --biased $(LIFT_BIASED) --seed $(LIFT_SEED) \
	  --unidasm $(LOCAL_UNIDASM) $(LIFT_REST_ARGS) $(LIFT_IMAGES)

# A canonical image or the program the OS loads runs hundreds of states of many
# passes, so it is worth optimising; a random program runs a handful of passes, and
# optimising its thousands of straight-line slots costs far more than the check.
LIFT_ESP_HEADERS := $(wildcard ../../src/dp4_esp_*.h)

$(LIFT_OBJ)/liftreal%.o: $(LIFT_GEN)/liftreal%.c $(LIFT_ESP_HEADERS)
	@mkdir -p $(LIFT_OBJ)
	$(CC) $(LIFT_STRICT) -O1 -I../../src -I$(LIFT_GEN) -c $< -o $@

$(LIFT_OBJ)/%.o: $(LIFT_GEN)/%.c $(LIFT_ESP_HEADERS)
	@mkdir -p $(LIFT_OBJ)
	$(CC) $(LIFT_STRICT) -O0 -I../../src -I$(LIFT_GEN) -c $< -o $@

# The check drives a case through the recorder's own frame path, esp_replay::frame,
# to prove that boundary lands on the image's END.
$(OUT)/lift_check: $(OUT)/lift_check.o $(LIFT_OBJECTS) $(ES5510_OBJECTS) $(BOARD_OBJECTS) \
                  $(M6800_OBJECTS) $(OUT)/esp_replay.o
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/lift_check.o: lift_check.cpp esp_replay.h $(LIFT_GEN)/lift_cases.h $(LIFT_ESP_HEADERS) | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) \
	  -I../../src -I$(LIFT_GEN) -c $< -o $@

.PHONY: lift-check lift-check-with lift-clean

# Same two-compiler rule as check: a diagnostic only one of them emits cannot hide.
lift-check:
	@$(MAKE) --no-print-directory lift-check-with CXX=$(CXX) CC=$(CC)
	@if command -v clang++ >/dev/null 2>&1; then \
	  $(MAKE) --no-print-directory lift-check-with CXX=clang++ CC=clang \
	    OUT=../../build/harness-clang LIFT_OBJ=../../build/harness-clang/lift; \
	else \
	  echo 'SKIP the clang++ run: clang++ is not installed'; \
	fi

lift-check-with: $(OUT)/lift_check
	@echo "# $(CXX)"
	@$(OUT)/lift_check

lift-clean:
	rm -rf $(LIFT_GEN) ../../build/harness/lift ../../build/harness-clang/lift

# ======================> OS session recorder
# Boots the OS once, recalls a factory preset and replays the host writes into a
# fresh ESP core. Kept out of `check`: one boot alone is a second under the
# sanitizers, so the recorder's own checks run on their own target.

SESSION_TARGETS := $(OUT)/session_check $(OUT)/dp4_session_probe $(OUT)/dp4_firmware_check
SESSION_OBJECTS := $(OUT)/os_session.o $(OUT)/esp_replay.o $(OUT)/dp4_firmware.o \
                   $(OUT)/dp4_firmware_multi.o $(OUT)/esp_chain.o

.PHONY: session-check session-check-with session-check-full

session-check:
	@$(MAKE) --no-print-directory session-check-with CXX=$(CXX) OUT=../../build/harness
	@if command -v clang++ >/dev/null 2>&1; then \
	  $(MAKE) --no-print-directory session-check-with CXX=clang++ OUT=../../build/harness-clang; \
	else \
	  echo 'SKIP the clang++ run: clang++ is not installed'; \
	fi

session-check-with: $(SESSION_TARGETS)
	@echo "# $(CXX) session"
	@$(OUT)/session_check
	@$(OUT)/dp4_firmware_check

session-check-full: $(SESSION_TARGETS)
	@echo "# $(CXX) session (five algorithm families, 12000 passes each)"
	@$(OUT)/session_check --full

$(OUT)/session_check: $(OUT)/session_check.o $(SESSION_OBJECTS) $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/dp4_session_probe: $(OUT)/dp4_session_probe.o $(SESSION_OBJECTS) $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/dp4_firmware_check: $(OUT)/dp4_firmware_check.o $(SESSION_OBJECTS) $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/os_session.o: os_session.cpp os_session.h hd6303_board.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/esp_replay.o: esp_replay.cpp esp_replay.h os_session.h hd6303_board.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/session_check.o: session_check.cpp os_session.h esp_replay.h esp_stream.h hd6303_board.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/dp4_session_probe.o: dp4_session_probe.cpp os_session.h esp_replay.h esp_stream.h hd6303_board.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

# What one window of the serial-I/O tail library does to the audio, which
# reverse_engineering/tail_windows.py checks its model against:
#   make tail-probe [TAIL_WINDOW=n]
TAIL_WINDOW ?= -1

.PHONY: tail-probe

tail-probe:
	@$(MAKE) --no-print-directory OUT=../../build/harness $(OUT)/tail_probe
	@$(OUT)/tail_probe $(TAIL_WINDOW)

$(OUT)/tail_probe: $(OUT)/tail_probe.o $(SESSION_OBJECTS) $(BOARD_OBJECTS) $(M6800_OBJECTS) \
                   $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/tail_probe.o: tail_probe.cpp esp_replay.h esp_stream.h os_session.h hd6303_board.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

# What the ROM's 1U factory presets hold and play, which the library checks
# tests/dp4_preset_audio.c and tests/dp4_preset_json.c render through libdp4 and
# compare sample for sample.
.PHONY: preset-audio-dump

preset-audio-dump:
	@$(MAKE) --no-print-directory OUT=../../build/harness $(OUT)/preset_audio_dump
	@$(OUT)/preset_audio_dump ../firmware

$(OUT)/preset_audio_dump: $(OUT)/preset_audio_dump.o $(SESSION_OBJECTS) $(BOARD_OBJECTS) \
                          $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/preset_audio_dump.o: preset_audio_dump.cpp esp_replay.h os_session.h hd6303_board.h | \
                             $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

# What the OS holds after a factory-preset recall, which reverse_engineering/export_presets.py
# checks its decode against.
.PHONY: factory-preset-dump

factory-preset-dump:
	@$(MAKE) --no-print-directory OUT=../../build/harness $(OUT)/factory_preset_dump

$(OUT)/factory_preset_dump: $(OUT)/factory_preset_dump.o $(SESSION_OBJECTS) $(BOARD_OBJECTS) \
                            $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/factory_preset_dump.o: factory_preset_dump.cpp os_session.h hd6303_board.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

# The recorder adapter reads the test framework's own description header, so a change
# there has to rebuild it too.
$(OUT)/dp4_firmware.o: dp4_firmware.cpp dp4_firmware.h dp4_firmware_multi.h os_session.h \
                       esp_replay.h $(wildcard ../../tests/*.h) | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(RECORDER_INCLUDES) -c $< -o $@

$(OUT)/dp4_firmware_check.o: dp4_firmware_check.cpp dp4_firmware.h os_session.h esp_replay.h \
                             hd6303_board.h $(wildcard ../../tests/*.h) | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(RECORDER_INCLUDES) -c $< -o $@

# ======================> recorder with the real firmware
# The fixture recorder (tests/dp4_record.c) linked against this adapter instead of
# the framework's stand-in: the C files build as C17 with the repository's strict
# flags, the harness and the adapter as C++, at -O2 and without sanitizers because
# a recording runs hundreds of fresh sessions. `dp4-record-fw-san` is the same
# binary with the sanitizers on, for checks.

RECORDER_STRICT := -std=c17 -Wall -Wextra -Werror -Wpedantic -Wformat=2 -Wshadow -Wundef \
                   -Wcast-qual -Wpointer-arith -Wwrite-strings -Wstrict-prototypes \
                   -Wold-style-definition -Wmissing-prototypes -Wredundant-decls \
                   -Wdouble-promotion -Wvla -Wswitch-enum -Wconversion -Wsign-conversion
RECORDER_CXXFLAGS ?= -std=c++23 -O2
RECORDER_SANITIZERS ?=
RECORDER_OUT := $(OUT)-recorder
# An effect description's native adapter calls the effect module, so the recorder
# carries the whole library: the framework's own stand-in adapter needs only the
# conversion helpers, a real algorithm needs its setup and process code.
RECORDER_C := ../../tests/dp4_record.c ../../tests/dp4_fixture.c ../../tests/dp4_signal.c \
              ../../tests/dp4_selftest.c $(wildcard ../../tests/effect_*.c) \
              $(wildcard ../../tests/firmware_*.c) $(wildcard ../../src/*.c)
RECORDER_C_OBJECTS := $(patsubst ../../%.c,$(RECORDER_OUT)/%.o,$(RECORDER_C))
RECORDER_CXX_OBJECTS := $(RECORDER_OUT)/fw/dp4_firmware.o $(RECORDER_OUT)/fw/os_session.o \
                        $(RECORDER_OUT)/fw/esp_replay.o $(RECORDER_OUT)/fw/hd6303_board.o \
                        $(RECORDER_OUT)/fw/dp4_firmware_multi.o $(RECORDER_OUT)/fw/esp_chain.o
RECORDER_MAME_OBJECTS := $(RECORDER_OUT)/fw/es5510.o $(RECORDER_OUT)/fw/es5510d.o \
                         $(RECORDER_OUT)/fw/m6800.o $(RECORDER_OUT)/fw/m6801.o \
                         $(RECORDER_OUT)/fw/6800dasm.o

# These objects embed the board or a replay core, including through other headers.
$(SESSION_OBJECTS) $(RECORDER_CXX_OBJECTS) $(OUT)/lift_check.o $(OUT)/multiunit_check.o \
  $(OUT)/multiunit_wiring.o: hd6303_board.h

.PHONY: dp4-record-fw dp4-record-fw-san recorder-clean

dp4-record-fw: $(RECORDER_OUT)/dp4_record_fw
	@echo "recorder: $(RECORDER_OUT)/dp4_record_fw (DP4_FIRMWARE_DIR=$(abspath ../firmware))"

dp4-record-fw-san:
	@$(MAKE) --no-print-directory dp4-record-fw RECORDER_SANITIZERS="$(SANITIZERS)" \
	  RECORDER_OUT=$(OUT)-recorder-san

recorder-clean:
	rm -rf $(OUT)-recorder $(OUT)-recorder-san

$(RECORDER_OUT)/dp4_record_fw: $(RECORDER_C_OBJECTS) $(RECORDER_CXX_OBJECTS) $(RECORDER_MAME_OBJECTS)
	$(CXX) $(RECORDER_CXXFLAGS) $(RECORDER_SANITIZERS) -o $@ $^

$(RECORDER_OUT)/fw/dp4_firmware.o: dp4_firmware.cpp dp4_firmware.h os_session.h esp_replay.h \
                                   $(wildcard ../../tests/*.h) | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS) $(RECORDER_SANITIZERS) $(RECORDER_INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw/os_session.o: os_session.cpp os_session.h hd6303_board.h | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS) $(RECORDER_SANITIZERS) $(INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw/esp_replay.o: esp_replay.cpp esp_replay.h os_session.h hd6303_board.h | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS) $(RECORDER_SANITIZERS) $(INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw/dp4_firmware_multi.o: dp4_firmware_multi.cpp dp4_firmware_multi.h \
                                         dp4_firmware.h esp_chain.h esp_replay.h os_session.h | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS) $(RECORDER_SANITIZERS) $(RECORDER_INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw/esp_chain.o: esp_chain.cpp esp_chain.h esp_replay.h os_session.h | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS) $(RECORDER_SANITIZERS) $(INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw/hd6303_board.o: hd6303_board.cpp hd6303_board.h | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS) $(RECORDER_SANITIZERS) $(INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw/es5510.o: mame/es5510.cpp | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS_MAME) $(RECORDER_SANITIZERS) $(INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw/es5510d.o: mame/es5510d.cpp | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS_MAME) $(RECORDER_SANITIZERS) $(INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw/m6800.o: mame/m6800.cpp mame/m6800.h mame/6800ops.hxx | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS_MAME) $(RECORDER_SANITIZERS) $(INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw/m6801.o: mame/m6801.cpp mame/m6801.h | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS_MAME) $(RECORDER_SANITIZERS) $(INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw/6800dasm.o: mame/6800dasm.cpp | $(RECORDER_OUT)/fw
	$(CXX) $(RECORDER_CXXFLAGS) $(WARNINGS_MAME) $(RECORDER_SANITIZERS) $(INCLUDES) -c $< -o $@

# The framework headers decide which effects the recorder links (dp4_effects.h) and
# what each one describes, so a header change has to rebuild these objects too.
$(RECORDER_OUT)/%.o: ../../%.c $(wildcard ../../tests/*.h) $(wildcard ../../src/*.h)
	@mkdir -p $(@D)
	$(CC) $(RECORDER_STRICT) -O2 $(RECORDER_SANITIZERS) $(RECORDER_INCLUDES) -c $< -o $@

$(RECORDER_OUT)/fw:
	mkdir -p $@

# ======================> native effect pilot: the rest-state dump
# rest_dump prints the ESP state the OS leaves one algorithm in, for a native
# effect's state_init (reverse_engineering/gen_effect.py reads it). It needs the
# same session and replay objects as the recorder, at the recorder's own speed.

PILOT_REST_DUMP ?= $(OUT)/dp4_rest_dump

.PHONY: pilot-rest-dump pilot-rest-dump-clean

pilot-rest-dump: $(PILOT_REST_DUMP)
	@echo "rest dump: $(PILOT_REST_DUMP)"

pilot-rest-dump-clean:
	rm -f $(PILOT_REST_DUMP) $(OUT)/rest_dump.o

$(PILOT_REST_DUMP): $(OUT)/rest_dump.o $(SESSION_OBJECTS) $(BOARD_OBJECTS) $(M6800_OBJECTS) \
                    $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/rest_dump.o: rest_dump.cpp dp4_firmware_multi.h esp_replay.h os_session.h hd6303_board.h \
                    $(wildcard ../../tests/*.h) | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(RECORDER_INCLUDES) -c $< -o $@

# ======================> multi-unit serial chain
# Algorithms that occupy more than one ESP exchange audio over the board's serial
# links. The chain, its checks and the probe that reads what a recall loads build
# here, in a private OUT.

MULTI_OUT ?= ../../build/harness-multi

.PHONY: multi-probe multi-check multi-wiring multi-clean

multi-probe:
	@$(MAKE) --no-print-directory OUT=$(MULTI_OUT) $(MULTI_OUT)/dp4_multi_probe

multi-wiring:
	@$(MAKE) --no-print-directory OUT=$(MULTI_OUT) $(MULTI_OUT)/dp4_multi_wiring
	@$(MULTI_OUT)/dp4_multi_wiring

multi-check:
	@$(MAKE) --no-print-directory OUT=$(MULTI_OUT) $(MULTI_OUT)/dp4_multiunit_check
	@echo "# $(CXX) multi"
	@$(MULTI_OUT)/dp4_multiunit_check

multi-clean:
	rm -rf $(MULTI_OUT)

$(MULTI_OUT)/dp4_multi_probe: $(OUT)/multiunit_probe.o $(SESSION_OBJECTS) \
                              $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/multiunit_probe.o: multiunit_probe.cpp os_session.h hd6303_board.h mame/es5510d.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(MULTI_OUT)/dp4_multiunit_check: $(OUT)/multiunit_check.o $(SESSION_OBJECTS) \
                                  $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/esp_chain.o: esp_chain.cpp esp_chain.h esp_replay.h os_session.h | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(INCLUDES) -c $< -o $@

$(OUT)/dp4_firmware_multi.o: dp4_firmware_multi.cpp dp4_firmware_multi.h dp4_firmware.h \
                             esp_chain.h esp_replay.h os_session.h $(wildcard ../../tests/*.h) | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(RECORDER_INCLUDES) -c $< -o $@

$(MULTI_OUT)/dp4_multi_wiring: $(OUT)/multiunit_wiring.o $(SESSION_OBJECTS) \
                              $(BOARD_OBJECTS) $(M6800_OBJECTS) $(ES5510_OBJECTS)
	$(CXX) $(CXXFLAGS) $(SANITIZERS) -o $@ $^

$(OUT)/multiunit_wiring.o: multiunit_wiring.cpp esp_chain.h esp_replay.h os_session.h \
                           $(wildcard ../../tests/*.h) | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(RECORDER_INCLUDES) -c $< -o $@

$(OUT)/multiunit_check.o: multiunit_check.cpp dp4_firmware_multi.h dp4_firmware.h esp_chain.h \
                          esp_replay.h os_session.h $(wildcard ../../tests/*.h) | $(OUT)
	$(CXX) $(CXXFLAGS) $(WARNINGS) $(SANITIZERS) $(RECORDER_INCLUDES) -c $< -o $@
