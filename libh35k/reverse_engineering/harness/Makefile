# Build the H3500 co-simulation harness into ../../build/harness.
ROOT := ../..
BUILD := $(ROOT)/build/harness
MAME := ../third_party/mame/src/devices/cpu
CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Werror
INCLUDES := -Imame_shim -I$(MAME)/m6809 -I$(MAME)/tms320c1x -I$(BUILD)/gen

OWN_SRC := board.cpp h35k_cosim.cpp
OWN_OBJ := $(OWN_SRC:%.cpp=$(BUILD)/obj/%.o)
MAME_SRC := $(MAME)/m6809/m6809.cpp $(MAME)/m6809/6x09dasm.cpp \
            $(MAME)/tms320c1x/tms320c1x.cpp $(MAME)/tms320c1x/tms320c1x_dasm.cpp
MAME_OBJ := $(BUILD)/obj/m6809.o $(BUILD)/obj/6x09dasm.o \
            $(BUILD)/obj/tms320c1x.o $(BUILD)/obj/tms320c1x_dasm.o
HEADERS := board.h h35k_cosim.h mame_shim/emu.h mame_shim/logmacro.h

.PHONY: all clean traces

all: $(BUILD)/h35k_cosim $(BUILD)/h35k_sweep $(BUILD)/libh35k_cosim.a

$(BUILD)/gen/cpu/m6809/m6809.hxx: $(MAME)/m6809/m6809.lst $(MAME)/m6809/base6x09.lst \
                                  $(MAME)/m6809/m6809make.py
	@mkdir -p $(dir $@)
	python3 $(MAME)/m6809/m6809make.py $(MAME)/m6809/m6809.lst > $@

$(BUILD)/obj/%.o: %.cpp $(HEADERS) $(BUILD)/gen/cpu/m6809/m6809.hxx
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/obj/m6809.o: $(MAME)/m6809/m6809.cpp $(BUILD)/gen/cpu/m6809/m6809.hxx $(HEADERS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -Wno-unused-parameter -c $< -o $@

$(BUILD)/obj/6x09dasm.o: $(MAME)/m6809/6x09dasm.cpp $(HEADERS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -Wno-unused-parameter -Wno-sign-compare -c $< -o $@

$(BUILD)/obj/tms320c1x.o: $(MAME)/tms320c1x/tms320c1x.cpp $(HEADERS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -Wno-unused-parameter -c $< -o $@

$(BUILD)/obj/tms320c1x_dasm.o: $(MAME)/tms320c1x/tms320c1x_dasm.cpp $(HEADERS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -Wno-unused-parameter -c $< -o $@

$(BUILD)/libh35k_cosim.a: $(OWN_OBJ) $(MAME_OBJ)
	ar rcs $@ $^

$(BUILD)/h35k_cosim: $(BUILD)/obj/main.o $(BUILD)/libh35k_cosim.a
	$(CXX) $(CXXFLAGS) $^ -o $@

$(BUILD)/h35k_sweep: $(BUILD)/obj/sweep.o $(BUILD)/libh35k_cosim.a
	$(CXX) $(CXXFLAGS) $^ -o $@

traces: all
	./trace_delay.sh

clean:
	rm -rf $(BUILD)
