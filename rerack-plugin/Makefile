# ReRack Vintage Digital: an iPlug2 VST3 host for the device libraries.
#
#   make                 the VST3 bundle, build/out/ReRackVintageDigital.vst3 (the default)
#   make test            build and run the tests
#   make test-asan       the tests again under ASan and UBSan
#   make test-plugin     the VST3 processor and editor in headless hosts under ASan
#   make vst3shot        that host, build/tools/vst3shot (see tools/vst3shot/README.md)
#   make catalog         write the plugin and full device catalogs
#   make factory-presets regenerate library banks under build/factory-presets for comparison
#   make install         copy the bundle into VST3_DIR (~/.vst3), replacing an older copy
#   make clean           remove build/
#
# Only the external SDKs under lib/ are submodules.

CC ?= cc
CXX ?= c++
GIT ?= git
PKG_CONFIG ?= pkg-config
BUILD ?= build
IPLUG2 ?= lib/iplug2
VST3_SDK ?= lib/vst3sdk
DEVICE_ROOT ?= ..
VST3_DIR ?= $(HOME)/.vst3
PRESETS_DIR ?= $(BUILD)/factory-presets

ARCH := $(shell uname -m)
OPT := -O3 -DNDEBUG
STRICT_WARNINGS := -Wall -Wextra -Wpedantic -Wshadow -Wconversion
DEPFLAGS := -MD -MP

VST3_DIRS := $(addprefix $(VST3_SDK)/,base pluginterfaces public.sdk)
SDK_STAMPS := $(IPLUG2)/iPlug2.cmake $(addsuffix /LICENSE.txt,$(VST3_DIRS)) \
              lib/clap/CMakeLists.txt lib/clap-helpers/CMakeLists.txt
MISSING_SDKS := $(dir $(filter-out $(wildcard $(SDK_STAMPS)),$(SDK_STAMPS)))

# One checkout even on a parallel first build. Leave populated SDK trees alone.
$(SDK_STAMPS) &:
	@GIT="$(GIT)" sh tools/fetch-sdks.sh $(patsubst %/,%,$(MISSING_SDKS))

$(IPLUG2)/%: | $(SDK_STAMPS)
	@:

$(VST3_SDK)/%: | $(SDK_STAMPS)
	@:

# Device order determines the catalog indices stored in older sessions.
DEVICE_NAMES := libgmajor2 libifx libh35k libdp4 libr4k
DEVICE_DIRS := $(addprefix $(DEVICE_ROOT)/,$(DEVICE_NAMES))
EFFECT_MAKEFILES := $(addsuffix /Makefile,$(DEVICE_DIRS))
MANIFESTS := $(addsuffix /rr.mk,$(DEVICE_DIRS))
REGISTRY := $(BUILD)/generated/rr_registry.h
LIMITS := $(BUILD)/generated/rr_limits.h
EFFECT_INCLUDES := -I$(dir $(REGISTRY)) $(addprefix -I,$(addsuffix /src,$(DEVICE_DIRS)))
PRESET_EXPORTS ?= $(addsuffix /build/factory_presets.json,$(DEVICE_DIRS))

define register_device
MODULES += $(1)
TEST_UNITS += $(2)
$(1)_DIR := $(dir $(lastword $(MAKEFILE_LIST)))
endef

include $(MANIFESTS)

# Dependency files don't track compiler flags, or switches between device checkouts.
BUILD_SETTINGS := $(BUILD)/generated/settings
.PHONY: force-settings
$(BUILD_SETTINGS): force-settings
	@mkdir -p $(@D)
	@printf '%s\n' '$(CC)' '$(CXX)' '$(OPT)' '$(DEVICE_ROOT)' '$(IPLUG2)' '$(VST3_SDK)' > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi

define build_device
EFFECT_LIBS += $(BUILD)/$(1)/lib$(1).a
$(BUILD)/$(1)/lib$(1).a: $(wildcard $($(1)_DIR)src/*.[ch] $($(1)_DIR)src/*.inc) $($(1)_DIR)Makefile Makefile $(BUILD_SETTINGS)
	@$$(MAKE) $$(if $$(filter $(BUILD_SETTINGS) Makefile,$$?),-B) --no-print-directory -C $($(1)_DIR) build CC='$(CC)' CFLAGS='$(OPT)' BUILD=$$(abspath $$(@D))
endef
$(foreach module,$(MODULES),$(eval $(call build_device,$(module))))

$(LIMITS): tools/catalog_limits.c $(REGISTRY) $(EFFECT_LIBS)
	$(CC) -std=c17 $(OPT) $(STRICT_WARNINGS) $(EFFECT_INCLUDES) -o $(@D)/catalog_limits $< $(EFFECT_LIBS) -lm
	$(@D)/catalog_limits > $@.tmp
	@mv $@.tmp $@

$(REGISTRY): Makefile $(MANIFESTS)
	@mkdir -p $(@D)
	@{ echo '#pragma once'; \
	   printf '#include <%s_device.h>\n' $(MODULES); \
	   echo 'static const rr_device *(*const rr_devices[])(void) = {'; \
	   printf '  %s_device,\n' $(MODULES); echo '};'; \
	   echo '#ifdef RR_TESTS'; echo 'enum {'; \
	   printf '  %s,\n' $(TEST_UNITS); echo '};'; \
	   echo '#define ISLAND_TEST_EFFECTS $(ISLAND_TEST_EFFECTS)'; \
	   echo '#define IDLE_TEST_EFFECTS $(IDLE_TEST_EFFECTS)'; \
	   echo '#define RESET_TEST_EFFECTS $(RESET_TEST_EFFECTS)'; echo '#endif'; \
	 } > $@.tmp
	@mv $@.tmp $@

# --- compile flags ----------------------------------------------------------

IGRAPHICS_DIR := $(IPLUG2)/Dependencies/IGraphics
# nlohmann's JSON, which the preset files are written with.
NLOHMANN_DIR := $(IPLUG2)/Dependencies/Extras

PLUGIN_LIBS := $(shell $(PKG_CONFIG) --libs gl glx x11-xcb xcb x11 xext)

IPLUG_INCLUDE_DIRS := \
  $(NLOHMANN_DIR) \
  $(IPLUG2)/IPlug/VST3 \
  $(VST3_SDK) \
  $(VST3_SDK)/pluginterfaces \
  $(VST3_SDK)/public.sdk \
  $(VST3_SDK)/public.sdk/source \
  $(VST3_SDK)/base \
  $(IPLUG2)/IPlug \
  $(IPLUG2)/WDL \
  $(IPLUG2)/IPlug/Extras \
  $(IGRAPHICS_DIR)/glad_GL3/include \
  $(IGRAPHICS_DIR)/NanoVG/src \
  $(IPLUG2)/IGraphics \
  $(IPLUG2)/IGraphics/Controls \
  $(IPLUG2)/IGraphics/Drawing \
  $(IPLUG2)/IGraphics/Platforms \
  $(IGRAPHICS_DIR)/STB \
  $(IGRAPHICS_DIR)/NanoSVG/src

# Only the VST3 entry points leave the library. A symbol it exported would be bound to whatever
# the host exports under the same name, its own copy of the VST3 SDK or of libstdc++ included.
HIDDEN := -fvisibility=hidden -fvisibility-inlines-hidden
EXPORTS := src/vst3.exports

PLUGIN_FLAGS := \
  -DIGRAPHICS_GL3 -DIGRAPHICS_NANOVG -DIPLUG_DSP=1 -DIPLUG_EDITOR=1 \
  -DOS_LINUX -DRELEASE -DSAMPLE_TYPE_FLOAT -DVST3_API \
  -I$(CURDIR)/src $(EFFECT_INCLUDES) \
  $(addprefix -isystem ,$(IPLUG_INCLUDE_DIRS)) \
  $(OPT) -std=c++17 -fPIC $(HIDDEN) -Wno-deprecated-declarations -fsigned-char \
  -include $(IPLUG2)/IPlug/IPlugLinuxHeaders.h \
  -Wno-multichar -Wno-stringop-overflow -Wno-stringop-overread
PLUGIN_C_FLAGS := $(filter-out -std=c++17 -fvisibility-inlines-hidden,$(PLUGIN_FLAGS))
TEST_FLAGS := -I$(CURDIR)/src -I$(NLOHMANN_DIR) $(EFFECT_INCLUDES) $(OPT) -std=c++17
RESAMPLER_FLAGS := -I$(CURDIR)/src $(OPT) -std=c++17 -fPIC $(HIDDEN)

# --- sources ----------------------------------------------------------------

CATALOG_SOURCES := src/EffectCatalog.cpp src/EffectEngine.cpp
CHAIN_SOURCES := src/BlockStrip.cpp src/ChainGraph.cpp src/ChainPlan.cpp \
                 src/ChainState.cpp src/DryNetwork.cpp src/LevelMeter.cpp src/MasterSection.cpp \
                 src/OutputStage.cpp src/PresetFile.cpp src/TempoReport.cpp src/TimeSync.cpp
PRESET_SOURCES := src/PresetLibrary.cpp
OUR_SOURCES := src/VintageDigital.cpp src/VintageDigitalEditor.cpp \
               src/ChainGridControl.cpp src/InputModeControl.cpp src/KnobPanel.cpp src/MasterPanel.cpp $(CHAIN_SOURCES) \
               $(PRESET_SOURCES) $(CATALOG_SOURCES)

IPLUG2_SOURCES := $(addprefix $(IPLUG2)/, \
  IPlug/VST3/IPlugVST3.cpp \
  IPlug/VST3/IPlugVST3_ProcessorBase.cpp \
  IPlug/IPlugAPIBase.cpp \
  IPlug/IPlugParameter.cpp \
  IPlug/IPlugPaths.cpp \
  IPlug/IPlugPluginBase.cpp \
  IPlug/IPlugProcessor.cpp \
  IPlug/IPlugTimer.cpp \
  IGraphics/IControl.cpp \
  IGraphics/IGraphics.cpp \
  IGraphics/IGraphicsEditorDelegate.cpp \
  IGraphics/Controls/IControls.cpp \
  IGraphics/Controls/IPopupMenuControl.cpp \
  IGraphics/Controls/ITextEntryControl.cpp \
  IGraphics/Platforms/IGraphicsLinux.cpp)

VST3_SOURCES := $(addprefix $(VST3_SDK)/, \
  base/source/baseiids.cpp \
  base/source/fdebug.cpp \
  base/source/fobject.cpp \
  base/source/fstring.cpp \
  base/source/updatehandler.cpp \
  base/source/timer.cpp \
  base/thread/source/flock.cpp \
  pluginterfaces/base/funknown.cpp \
  pluginterfaces/base/ustring.cpp \
  pluginterfaces/base/coreiids.cpp \
  public.sdk/source/common/pluginview.cpp \
  public.sdk/source/common/commoniids.cpp \
  public.sdk/source/vst/vstbus.cpp \
  public.sdk/source/vst/vstcomponent.cpp \
  public.sdk/source/vst/vstcomponentbase.cpp \
  public.sdk/source/vst/vstinitiids.cpp \
  public.sdk/source/vst/vstparameters.cpp \
  public.sdk/source/vst/vstsinglecomponenteffect.cpp \
  public.sdk/source/main/pluginfactory.cpp \
  public.sdk/source/main/linuxmain.cpp)

PLUGIN_C_SOURCES := \
  $(IGRAPHICS_DIR)/glad_GL3/src/glad.c \
  $(IGRAPHICS_DIR)/NanoVG/src/nanovg.c

RESAMPLER_SOURCES := src/Resampler.cpp src/MinimumPhase.cpp
HOST_TEST_DIRS := $(addsuffix /tests/host,$(DEVICE_DIRS))
PLAN_FIXTURES := $(wildcard $(addsuffix /*_chain_plan_fixtures.h,$(HOST_TEST_DIRS)))
PLAN_CASES := $(BUILD)/generated/rr_plan_fixtures.h
vpath %_test.cpp tests $(HOST_TEST_DIRS)
TEST_NAMES := $(sort $(basename $(notdir $(wildcard tests/*_test.cpp $(addsuffix /*_test.cpp,$(HOST_TEST_DIRS))))))
TEST_SOURCES := $(CHAIN_SOURCES) $(PRESET_SOURCES) $(CATALOG_SOURCES)
TOOL_SOURCES := tools/upgrade_presets.cpp tools/export_catalog.cpp

PLUGIN_OBJS := $(addprefix $(BUILD)/obj/plugin/,$(addsuffix .o,$(basename $(OUR_SOURCES) $(IPLUG2_SOURCES) $(VST3_SOURCES))))
STRICT_PLUGIN_OBJS := $(addprefix $(BUILD)/obj/plugin/,$(addsuffix .o,$(basename $(OUR_SOURCES))))
PLUGIN_C_OBJS := $(addprefix $(BUILD)/obj/plugin/,$(addsuffix .o,$(basename $(PLUGIN_C_SOURCES))))
RESAMPLER_OBJS := $(addprefix $(BUILD)/obj/lib/,$(addsuffix .o,$(basename $(RESAMPLER_SOURCES))))
TEST_OBJS := $(addprefix $(BUILD)/obj/test/,$(addsuffix .o,$(basename $(TEST_SOURCES))))
TOOL_OBJS := $(addprefix $(BUILD)/obj/test/,$(addsuffix .o,$(basename $(TOOL_SOURCES))))
# The headless host of tools/vst3shot, built from the SDK's hosting sources. Its flags are read
# only when it is built, so a build of the bundle does not ask for Xtst and libpng.
VST3SHOT := $(BUILD)/tools/vst3shot
HOST_TEST := $(BUILD)/tests/vst3_host
VST3SHOT_SOURCES := tools/vst3shot/vst3shot.cpp $(addprefix $(VST3_SDK)/, \
  base/source/baseiids.cpp \
  base/source/fdebug.cpp \
  base/source/fobject.cpp \
  base/source/fstring.cpp \
  base/source/updatehandler.cpp \
  base/thread/source/flock.cpp \
  pluginterfaces/base/coreiids.cpp \
  pluginterfaces/base/funknown.cpp \
  pluginterfaces/base/ustring.cpp \
  public.sdk/source/common/commoniids.cpp \
  public.sdk/source/common/commonstringconvert.cpp \
  public.sdk/source/vst/vstinitiids.cpp \
  public.sdk/source/vst/moduleinfo/moduleinfoparser.cpp \
  public.sdk/source/vst/utility/stringconvert.cpp \
  public.sdk/source/vst/hosting/eventlist.cpp \
  public.sdk/source/vst/hosting/hostclasses.cpp \
  public.sdk/source/vst/hosting/module.cpp \
  public.sdk/source/vst/hosting/module_linux.cpp \
  public.sdk/source/vst/hosting/parameterchanges.cpp \
  public.sdk/source/vst/hosting/pluginterfacesupport.cpp)
VST3SHOT_OBJS := $(addprefix $(BUILD)/obj/vst3shot/,$(addsuffix .o,$(basename $(VST3SHOT_SOURCES))))
VST3SHOT_FLAGS = -O2 -std=c++17 -DRELEASE=1 -isystem $(VST3_SDK) \
                 $(shell $(PKG_CONFIG) --cflags x11 xtst libpng)
VST3SHOT_LIBS = $(shell $(PKG_CONFIG) --libs x11 xtst libpng) -lpthread -ldl
# The SDK converts strings with a class C++17 deprecates.
VST3SHOT_WARNINGS := -Wno-deprecated-declarations
UPGRADE_PRESETS := $(BUILD)/tools/upgrade_presets
EXPORT_CATALOG := $(BUILD)/tools/export_catalog
CATALOG_JSON := $(BUILD)/catalog.json
DEVICE_CATALOG := $(BUILD)/device-catalog.json
CATALOG_TEST_OBJS := $(addprefix $(BUILD)/obj/test/,$(addsuffix .o,$(basename $(CATALOG_SOURCES))))
CHAIN_TEST_OBJS := $(addprefix $(BUILD)/obj/test/,$(addsuffix .o,$(basename $(CHAIN_SOURCES) $(PRESET_SOURCES))))

PLUGIN_ORDER := $(SDK_STAMPS) $(EFFECT_MAKEFILES)

# --- targets ----------------------------------------------------------------

BUNDLE_NAME := ReRackVintageDigital
BUNDLE := $(BUILD)/out/$(BUNDLE_NAME).vst3
PLUGIN_SO := $(BUNDLE)/Contents/$(ARCH)-linux/$(BUNDLE_NAME).so
PLUGIN_TTF := $(BUNDLE)/Contents/Resources/ttf/Roboto-Regular.ttf
FONT_SOURCE := $(IPLUG2)/Examples/IPlugEffect/resources/fonts/Roboto-Regular.ttf

# The factory presets ship inside the bundle, where the plugin finds them beside its library.
BUNDLE_PRESETS := $(BUNDLE)/Contents/Resources/presets
PRESET_ROOTS := $(wildcard $(addsuffix /presets,$(DEVICE_DIRS)))

TESTS := $(addprefix $(BUILD)/tests/,$(TEST_NAMES))
TEST_MAIN_OBJS := $(addsuffix .o,$(addprefix $(BUILD)/obj/test/tests/,$(TEST_NAMES)))

# The tests again under AddressSanitizer and UndefinedBehaviorSanitizer. The effect libraries and
# their fixture tables are the unsanitized ones.
ASAN_BUILD := $(BUILD)/asan
ASAN_FLAGS := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer \
              -g -O1 -std=c++17 -DNDEBUG -fPIC -I$(CURDIR)/src -I$(NLOHMANN_DIR) $(EFFECT_INCLUDES)
ASAN_LIB_SOURCES := $(CHAIN_SOURCES) $(PRESET_SOURCES) $(RESAMPLER_SOURCES) $(CATALOG_SOURCES)
ASAN_LIB_OBJS := $(addprefix $(ASAN_BUILD)/obj/,$(addsuffix .o,$(basename $(ASAN_LIB_SOURCES))))
ASAN_TESTS := $(addprefix $(ASAN_BUILD)/tests/,$(notdir $(TESTS)))

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

all: check-descriptors $(PLUGIN_SO) $(PLUGIN_TTF) stage-presets

check-descriptors: | $(EFFECT_MAKEFILES)
	@set -e; for dir in $(wordlist 2,$(words $(DEVICE_DIRS)),$(DEVICE_DIRS)); do \
	  for f in rr_device.h rr_value.h rr_engine.inc; do cmp $(firstword $(DEVICE_DIRS))/src/$$f $$dir/src/$$f; done; \
	done

$(BUILD)/tests/device_test: tests/device_test.c $(LIMITS)
	@mkdir -p $(@D)
	$(CC) -std=c17 $(OPT) $(STRICT_WARNINGS) $(EFFECT_INCLUDES) -o $@ $< $(EFFECT_LIBS) -lm

test: check-descriptors $(BUILD)/tests/device_test $(TESTS)
	@set -e; for test in $(BUILD)/tests/device_test $(TESTS); do echo "run $$test"; $$test; done

test-asan: $(ASAN_TESTS)
	@set -e; for test in $(ASAN_TESTS); do echo "run $$test"; $$test; done

# The plugin's shell and editor, which no other test links: an ASan build of the bundle in the
# vst3shot host, on a private X server from xvfb-run.
SHELL_BUILD := $(BUILD)/asan-plugin

test-plugin: $(VST3SHOT) $(HOST_TEST)
	@command -v xvfb-run > /dev/null || { echo "test-plugin: needs xvfb-run"; exit 1; }
	$(MAKE) BUILD=$(SHELL_BUILD) CXX='$(CXX) -fsanitize=address' \
	  OPT='-O1 -g -fsanitize=address -fno-omit-frame-pointer -DNDEBUG' all
	LD_PRELOAD=$$($(CXX) -print-file-name=libasan.so) $(HOST_TEST) $(SHELL_BUILD)/out/$(BUNDLE_NAME).vst3
	tests/plugin_shell_test.sh $(VST3SHOT) $(SHELL_BUILD)/out/$(BUNDLE_NAME).vst3 \
	  $$($(CXX) -print-file-name=libasan.so)

# Regenerate one library in its own folder:
# make factory-presets PRESET_EXPORTS=/tmp/factory_presets.json PRESETS_DIR=build/one-bank
catalog: $(CATALOG_JSON) $(DEVICE_CATALOG)

$(CATALOG_JSON): $(EXPORT_CATALOG)
	$(EXPORT_CATALOG) $@

$(DEVICE_CATALOG): $(EXPORT_CATALOG)
	$(EXPORT_CATALOG) $@ --devices

factory-presets: $(DEVICE_CATALOG) $(UPGRADE_PRESETS)
	python3 tools/import_factory_presets.py --catalog $(DEVICE_CATALOG) \
	  --out $(PRESETS_DIR) $(PRESET_EXPORTS)
	$(UPGRADE_PRESETS) $(PRESETS_DIR)

install: all
	@set -eu; \
	dir="$(VST3_DIR)"; test -n "$$dir"; mkdir -p -- "$$dir"; \
	target="$$dir/$(BUNDLE_NAME).vst3"; \
	stage=$$(mktemp -d -- "$$dir/.rerack-XXXXXX"); \
	trap 'rm -rf -- "$$stage/new"; rmdir -- "$$stage"' EXIT; \
	cp -R -- "$(BUNDLE)" "$$stage/new"; \
	if test -e "$$target" || test -L "$$target"; then mv -T -- "$$target" "$$stage/old"; fi; \
	if ! mv -T -- "$$stage/new" "$$target"; then \
	  mv -T -- "$$stage/old" "$$target"; exit 1; \
	fi; \
	rm -rf -- "$$stage/old"

clean:
	rm -rf -- "$(BUILD)"

$(PLUGIN_SO): $(PLUGIN_OBJS) $(PLUGIN_C_OBJS) $(RESAMPLER_OBJS) $(EFFECT_LIBS) $(EXPORTS)
	@mkdir -p $(@D)
	$(CXX) -fPIC -O3 -shared -Wl,-z,defs -Wl,--version-script=$(EXPORTS) -static-libstdc++ -static-libgcc \
	  -o $@ $(filter-out $(EXPORTS),$^) $(PLUGIN_LIBS) -lpthread -ldl

$(PLUGIN_TTF): | $(SDK_STAMPS)
	@mkdir -p $(@D)
	cp -f $(FONT_SOURCE) $@

.PHONY: stage-presets
stage-presets: $(DEVICE_CATALOG) $(UPGRADE_PRESETS)
	rm -rf $(BUNDLE_PRESETS)
	mkdir -p $(BUNDLE_PRESETS)
ifneq ($(strip $(PRESET_ROOTS)),)
	python3 tools/import_factory_presets.py --stage --catalog $(DEVICE_CATALOG) \
	  --out $(BUNDLE_PRESETS) $(PRESET_ROOTS)
	$(UPGRADE_PRESETS) $(BUNDLE_PRESETS)
endif

$(TESTS) $(ASAN_TESTS): | stage-presets

$(TESTS): $(BUILD)/tests/%: $(BUILD)/obj/test/tests/%.o $(CHAIN_TEST_OBJS) $(CATALOG_TEST_OBJS) \
  $(RESAMPLER_OBJS) $(EFFECT_LIBS)
	@mkdir -p $(@D)
	$(CXX) $(OPT) -o $@ $^

$(UPGRADE_PRESETS): $(BUILD)/obj/test/tools/upgrade_presets.o $(CHAIN_TEST_OBJS) $(CATALOG_TEST_OBJS) \
                    $(RESAMPLER_OBJS) $(EFFECT_LIBS)
	@mkdir -p $(@D)
	$(CXX) $(OPT) -o $@ $^

$(EXPORT_CATALOG): $(BUILD)/obj/test/tools/export_catalog.o $(CATALOG_TEST_OBJS) $(EFFECT_LIBS)
	@mkdir -p $(@D)
	$(CXX) $(OPT) -o $@ $^

vst3shot: $(VST3SHOT)

$(VST3SHOT_OBJS): $(BUILD)/obj/vst3shot/%.o: %.cpp | $(SDK_STAMPS)
	@mkdir -p $(@D)
	$(CXX) $(VST3SHOT_FLAGS) $(VST3SHOT_WARNINGS) $(DEPFLAGS) -c $< -o $@

$(BUILD)/obj/vst3shot/tools/vst3shot/vst3shot.o: VST3SHOT_WARNINGS := $(STRICT_WARNINGS)

$(HOST_TEST): tests/vst3_host.cpp $(filter-out %/vst3shot.o,$(VST3SHOT_OBJS)) $(LIMITS)
	@mkdir -p $(@D)
	$(CXX) $(VST3SHOT_FLAGS) $(STRICT_WARNINGS) -Isrc $(EFFECT_INCLUDES) $(DEPFLAGS) \
	  -o $@ $< $(filter %.o,$^) $(VST3SHOT_LIBS)

# -rdynamic names the host's own frames in the backtrace it prints on a crash or a timeout.
$(VST3SHOT): $(VST3SHOT_OBJS)
	@mkdir -p $(@D)
	$(CXX) -rdynamic -o $@ $^ $(VST3SHOT_LIBS)

$(STRICT_PLUGIN_OBJS) $(TEST_OBJS) $(TOOL_OBJS) $(ASAN_LIB_OBJS): $(LIMITS)

$(TEST_MAIN_OBJS): $(BUILD)/obj/test/tests/%.o: %.cpp $(LIMITS) | $(SDK_STAMPS)
	@mkdir -p $(@D)
	$(CXX) $(TEST_FLAGS) $(TEST_DEFINES) $(STRICT_WARNINGS) $(DEPFLAGS) -c $< -o $@

ASAN_MAIN_OBJS := $(addprefix $(ASAN_BUILD)/obj/tests/,$(addsuffix .o,$(TEST_NAMES)))
$(ASAN_MAIN_OBJS): $(ASAN_BUILD)/obj/tests/%.o: %.cpp $(LIMITS) | $(SDK_STAMPS)
	@mkdir -p $(@D)
	$(CXX) $(ASAN_FLAGS) $(TEST_DEFINES) $(STRICT_WARNINGS) $(DEPFLAGS) -c $< -o $@

$(ASAN_BUILD)/obj/%.o: %.cpp | $(EFFECT_MAKEFILES) $(SDK_STAMPS)
	@mkdir -p $(@D)
	$(CXX) $(ASAN_FLAGS) $(TEST_DEFINES) $(STRICT_WARNINGS) $(DEPFLAGS) -c $< -o $@

$(ASAN_TESTS): $(ASAN_BUILD)/tests/%: $(ASAN_BUILD)/obj/tests/%.o $(ASAN_LIB_OBJS) $(EFFECT_LIBS)
	@mkdir -p $(@D)
	$(CXX) $(ASAN_FLAGS) -o $@ $^

$(PLUGIN_OBJS): $(BUILD)/obj/plugin/%.o: %.cpp | $(PLUGIN_ORDER)
	@mkdir -p $(@D)
	$(CXX) $(PLUGIN_FLAGS) $(PLUGIN_WARNINGS) $(DEPFLAGS) -c $< -o $@

$(STRICT_PLUGIN_OBJS): PLUGIN_WARNINGS := $(STRICT_WARNINGS)

$(PLUGIN_C_OBJS): $(BUILD)/obj/plugin/%.o: %.c | $(PLUGIN_ORDER)
	@mkdir -p $(@D)
	$(CC) $(PLUGIN_C_FLAGS) $(DEPFLAGS) -c $< -o $@

$(RESAMPLER_OBJS): $(BUILD)/obj/lib/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) $(RESAMPLER_FLAGS) $(STRICT_WARNINGS) $(DEPFLAGS) -c $< -o $@

$(TEST_OBJS) $(TOOL_OBJS): $(BUILD)/obj/test/%.o: %.cpp | $(EFFECT_MAKEFILES) $(SDK_STAMPS)
	@mkdir -p $(@D)
	$(CXX) $(TEST_FLAGS) $(TEST_DEFINES) $(STRICT_WARNINGS) $(DEPFLAGS) -c $< -o $@

$(PLAN_CASES): Makefile $(MANIFESTS) $(PLAN_FIXTURES)
	@mkdir -p $(@D)
	@printf '#include <%s>\n' $(notdir $(PLAN_FIXTURES)) > $@.tmp
	@mv $@.tmp $@

PLAN_TESTS := chain_plan_test.o input_routing_test.o latency_report_test.o converters_test.o full_band_dry_test.o
$(addprefix $(BUILD)/obj/test/tests/,$(PLAN_TESTS)) \
$(addprefix $(ASAN_BUILD)/obj/tests/,$(PLAN_TESTS)): $(PLAN_CASES)

$(PLUGIN_OBJS) $(PLUGIN_C_OBJS) $(RESAMPLER_OBJS) $(TEST_OBJS) $(TOOL_OBJS) $(TEST_MAIN_OBJS) \
  $(ASAN_LIB_OBJS) $(ASAN_MAIN_OBJS) $(VST3SHOT_OBJS): Makefile $(BUILD_SETTINGS)

$(TEST_MAIN_OBJS) $(ASAN_MAIN_OBJS): TEST_DEFINES = -DRR_TESTS -Itests $(addprefix -I,$(HOST_TEST_DIRS)) -include rr_registry.h \
  -DHOST_FIXTURES='"$(abspath $(dir $<)../fixtures)"' -DPRESETS_DIR='"$(abspath $(BUNDLE_PRESETS))"'

-include $(PLUGIN_OBJS:.o=.d) $(PLUGIN_C_OBJS:.o=.d) $(RESAMPLER_OBJS:.o=.d) $(TEST_OBJS:.o=.d) $(TEST_MAIN_OBJS:.o=.d) \
         $(TOOL_OBJS:.o=.d) $(VST3SHOT_OBJS:.o=.d) $(HOST_TEST).d \
         $(ASAN_LIB_OBJS:.o=.d) $(patsubst $(ASAN_BUILD)/tests/%,$(ASAN_BUILD)/obj/tests/%.d,$(ASAN_TESTS))

.PHONY: all test check-descriptors test-asan test-plugin vst3shot catalog factory-presets install clean
