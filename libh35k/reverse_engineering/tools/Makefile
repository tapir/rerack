CXX ?= g++
CXXFLAGS ?= -O2
CPPFLAGS ?=
WARN := -Wall -Wextra -Werror
STD := -std=c++17

OUT := ../../build/tools
OBJ := $(OUT)/obj
SHIM := shim
MAME := ../third_party/mame
TMS_DIR := $(MAME)/src/devices/cpu/tms320c1x
M6809_DIR := $(MAME)/src/devices/cpu/m6809

SHIM_HEADERS := $(wildcard $(SHIM)/*.h)
TOOL_HEADERS := dasm_common.h

.PHONY: all check clean

all: $(OUT)/tms32010-dasm $(OUT)/m6809-dasm

$(OUT)/tms32010-dasm: $(OBJ)/tms32010-dasm.o $(OBJ)/tms320c1x_dasm.o
	@mkdir -p $(@D)
	$(CXX) $(STD) $(CXXFLAGS) $^ -o $@

$(OUT)/m6809-dasm: $(OBJ)/m6809-dasm.o $(OBJ)/6x09dasm.o
	@mkdir -p $(@D)
	$(CXX) $(STD) $(CXXFLAGS) $^ -o $@

$(OBJ)/tms32010-dasm.o: tms32010-dasm.cpp $(TOOL_HEADERS) $(SHIM_HEADERS)
	@mkdir -p $(@D)
	$(CXX) $(STD) $(CPPFLAGS) $(CXXFLAGS) $(WARN) -I$(SHIM) -I$(TMS_DIR) -c $< -o $@

$(OBJ)/m6809-dasm.o: m6809-dasm.cpp $(TOOL_HEADERS) $(SHIM_HEADERS)
	@mkdir -p $(@D)
	$(CXX) $(STD) $(CPPFLAGS) $(CXXFLAGS) $(WARN) -I$(SHIM) -I$(M6809_DIR) -c $< -o $@

$(OBJ)/tms320c1x_dasm.o: $(TMS_DIR)/tms320c1x_dasm.cpp $(TMS_DIR)/tms320c1x_dasm.h $(SHIM_HEADERS)
	@mkdir -p $(@D)
	$(CXX) $(STD) $(CPPFLAGS) $(CXXFLAGS) $(WARN) -Wno-unused-parameter -I$(SHIM) -I$(TMS_DIR) -c $< -o $@

$(OBJ)/6x09dasm.o: $(M6809_DIR)/6x09dasm.cpp $(M6809_DIR)/6x09dasm.h $(SHIM_HEADERS)
	@mkdir -p $(@D)
	$(CXX) $(STD) $(CPPFLAGS) $(CXXFLAGS) $(WARN) -Wno-sign-compare -I$(SHIM) -I$(M6809_DIR) -c $< -o $@

check: all
	./check_dasm.sh

clean:
	rm -rf $(OBJ) $(OUT)/tms32010-dasm $(OUT)/m6809-dasm
