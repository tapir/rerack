#pragma once

#include "BlockStrip.h"
#include "BlockTempo.h"
#include "ChainGraph.h"
#include "ChainState.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

struct PresetSource
{
    std::string device;
    std::string bank;
    std::string number;
    std::string firmware;

    bool empty() const
    {
        return device.empty() && bank.empty() && number.empty() && firmware.empty();
    }
};

// One preset file: the graph it lays out, the raw value of every catalog knob of each block and its
// strip (indexed by slot, knobs in catalog order), and the settings it names.
struct Preset
{
    std::string name;
    PresetSource source;
    int bpmSource = -1; // -1 leaves the setting as it is
    bool hasManualBpm = false;
    double manualBpm = 0.0;
    StereoStrip master;
    bool hasMasterMix = false; // Absent in factory presets: leave both values and the link alone.
    ChainGraph graph;
    std::array<std::array<int, kBlockKnobs>, kBlockSlots> knobs {};
    std::array<StereoStrip, kBlockSlots> strips {};
    std::array<BlockTempo, kBlockSlots> tempo {}; // an Own BPM per slot, Follow when absent
    SyncSettings sync; // the note each synced knob follows, indexed like `knobs`
    std::vector<std::string> notes;
};

struct PresetDiagnostics
{
    std::string error; // set when the read failed
    std::vector<std::string> warnings; // what lenient mode clamped or left out
};

// Strict factory reads reject invalid settings and connections. Lenient user reads report
// clamped values and skipped entries. Version 1 converts native mix and level controls to strips.
bool readPreset (const std::string& text, bool strict, Preset& preset,
                 PresetDiagnostics& diagnostics);

// A strictly read file at the current version: a version 1 file gains its blocks' strips, loses
// their level and mix knobs and notes what the strips cannot hold; a current file comes back as it
// is. The rest of the text is kept as it was.
bool upgradePreset (const std::string& text, std::string& upgraded, std::string& error);

// Collects a graph's blocks and cables; each block's raw knob values come from `rawKnob`, its strip
// from `strip` and its sync notes from `syncNote`, which read them for the block's slot. Blocks are
// numbered from 0 in cell order, as a file orders them.
Preset presetFromGraph (const ChainGraph& graph, const std::function<int (int, int)>& rawKnob,
                        const std::function<StereoStrip (int)>& strip,
                        const std::function<int (int, int)>& syncNote = {},
                        const std::function<BlockTempo (int)>& tempo = {});

// The preset as file text at the current version, keys in the file format's order, every knob but
// the fixed ones included.
std::string writePreset (const Preset& preset);

// The plugin as a preset sees it, for the main thread.
struct PresetHost
{
    void* context = nullptr;
    bool (*setGraph) (void* context, const ChainGraph& graph) = nullptr;
    ChainParams params; // the plugin's parameters, where the knobs and the settings go
    // Sets one knob's sync note; called for every knob of every block, so a note a preset does not
    // name is cleared.
    void (*setSync) (void* context, int slot, int knob, int note) = nullptr;
    // Sets a block's tempo: its Own BPM, or Follow.
    void (*setTempo) (void* context, int slot, const BlockTempo& tempo) = nullptr;
};

// Applies a parsed preset: its graph, then the slot knob and strip parameters, then the settings.
bool applyPreset (const Preset& preset, const PresetHost& host, std::string& error);
