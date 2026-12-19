#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

#include "BlockTempo.h"
#include "ChainGraph.h"
#include "ChainPlan.h"
#include "EffectCatalog.h"
#include "EffectEngine.h"
#include "LevelMeter.h"
#include "ManualBeats.h"
#include "MasterSection.h"
#include "OutputStage.h"
#include "ParamLayout.h"
#include "PresetFile.h"
#include "TempoReport.h"
#include "TimeSync.h"

#include <array>
#include <atomic>
#include <limits>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

class VintageDigital final : public iplug::Plugin
{
public:
    explicit VintageDigital (const iplug::InstanceInfo& info);
    ~VintageDigital() override;

    // Main-thread edits reject invalid graphs without changing the current one.
    const ChainGraph& getGraph() const;
    const rr_channels* wetChannels (int cell) const;
    bool setGraph (const ChainGraph& next);

    // A knob that follows a note value (Off is 0): its note, the raw value the note gives at the
    // current BPM, and the setter. The note lives beside the host parameters; setting it never
    // touches the knob's own value. False refuses a knob that cannot sync.
    SyncView syncView (int slot, int knob) const;
    bool setSyncNote (int slot, int knob, int note);

    // The tempo the block in a slot runs at: its own, or the one the top bar sets. Setting it never
    // touches a host parameter. False refuses a slot the graph does not use.
    BlockTempo blockTempo (int slot) const;
    bool setBlockTempo (int slot, const BlockTempo& tempo);

    // What a tempo-driven knob of a block really runs, from the library's report.
    TempoReport tempoReport (int slot, int knob) const;

    void OnReset() override;
    void OnIdle() override;
    void OnUIClose() override;
    void OnRestoreState() override;
    void OnParamChangeUI (int paramIdx, iplug::EParamSource source) override;
    void ProcessBlock (iplug::sample** inputs, iplug::sample** outputs, int nFrames) override;

    Steinberg::tresult PLUGIN_API initialize (Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API process (Steinberg::Vst::ProcessData& data) override;
    Steinberg::tresult PLUGIN_API setupProcessing (Steinberg::Vst::ProcessSetup& setup) override;
    Steinberg::tresult PLUGIN_API setProcessing (Steinberg::TBool state) override;
    Steinberg::uint32 PLUGIN_API getLatencySamples() override;
    Steinberg::tresult PLUGIN_API getState (Steinberg::IBStream* stream) override;
    Steinberg::tresult PLUGIN_API setState (Steinberg::IBStream* stream) override;
    bool SerializeState (iplug::IByteChunk& chunk) const override;
    int UnserializeState (const iplug::IByteChunk& chunk, int startPos) override;
    Steinberg::tresult PLUGIN_API getParamValueByString (Steinberg::Vst::ParamID tag,
                                                         Steinberg::Vst::TChar* string,
                                                         Steinberg::Vst::ParamValue& valueNormalized) override;

private:
    // An engine and the De-pop snapshot copy the slot's crossfades run on.
    struct EnginePair
    {
        std::unique_ptr<IEngine> engine;
        std::unique_ptr<IEngine> shadow;
    };

    enum class Swap
    {
        idle,
        out, // fading the old plan out, then the pending plan takes over
        in
    };

    struct AutomationLane
    {
        Steinberg::Vst::IParamValueQueue* queue;
        int index;
        int offset;
        double value;
        bool continuous;
        int previousOffset;
        double previousValue;

        bool advance() noexcept;
    };

    void layoutEditor (iplug::igraphics::IGraphics& graphics);
    void refreshEditor();
    void checkSelection (const ChainGraph& next);
    void markDirty();

    // Editor: the Presets menu, the path prompts behind it and the status line under the top bar.
    void showPresetMenu();
    void promptPresetPath (bool save);
    void loadPresetFile (const std::string& path, bool strict);
    bool loadPreset (const Preset& preset, std::string& error);
    void savePresetFile (const std::string& path, bool confirmed = false);
    void setPresetLabel (const Preset& preset);
    void setEditorStatus (const std::string& text);
    void writeParamFromUI (int param, double normalized);
    void setManualBpm (double bpm);
    void tapTempo();

    struct EditorState;
    std::shared_ptr<EditorState> editor;

    // Main thread.
    bool commitGraph (const ChainGraph& next);
    int restoreState (const iplug::IByteChunk& chunk, int startPos, bool requireBypass);
    void graphChanged();
    void reportUnplayable();
    void updateSlotCells();
    const GridBlock* blockAtSlot (int slot) const;
    ChainParams chainParams();
    void applySlotDefaults (const ChainGraph& next);
    SyncSettings syncSettings() const;
    TempoSettings tempoSettings() const;
    void applySyncSettings (const SyncSettings& settings);
    void updateParamDetails();
    std::unique_ptr<ChainPlan> compilePlan (const ChainGraph& source, bool reuseEngines);
    bool resolveEngines (PlanBlockSpec& spec, bool reuse);
    bool engineInUse (IEngine* engine) const;
    void collectEngines();
    void collectRetired();
    void installPlan (std::unique_ptr<ChainPlan> plan, bool immediate);
    int knobLink (int slot, const EffectInfo& info, int knob) const;
    std::string blockDisplay (int slot, int knob, double normalized) const;

    // The tempo the blocks follow: the manual one, or the host's while BPM Source says DAW and the
    // host gives a usable one. Never NaN.
    double currentBpm() const;
    bool dawTempoActive() const;

    // Either thread: a slot's knob values as its engine takes them, with the sync notes and the
    // tempo applied. Returns the beat length the engine runs on.
    double readKnobValues (int slot, int unit, int effect, double bpm,
                           std::array<int, kMaxKnobs>& values) const;
    void readBlock (ChainPlan::Block& block, double rackBpm) const;

    StereoStrip readStrip (int slot) const;
    void updateLatency();
    void activatePending() noexcept;
    int fixedLatencyFrames() const;
    void clearMeter (int slot, int side);
    void resetMetersOf (const ChainGraph& next);
    ChainPlan* acquireLive() noexcept;
    void updateSwap() noexcept;
    int applyAutomation (int offset, int frames) noexcept;
    void renderRange (float* left, float* right, int offset, int nFrames);
    void swapPlans() noexcept;
    void applySwapFade (float* left, float* right, int frames) noexcept;

    ChainGraph graph;
    bool unplayable = false;
    std::atomic<int> plannedLatency { 0 };
    std::atomic<int> plannedLimitedLatency { 0 };
    std::atomic<int> activeLatency { 0 };
    std::atomic<bool> processing { false };
    int notifiedLatency = 0;
    std::atomic<bool> hostBypass { false };
    std::array<AutomationLane, totalParameterCount() + 1> automation;
    std::size_t lanes = 0;
    int paddedFrames = 0; // the fixed latency the live plan was built for, 0 while it follows the graph
    int plannedConverters = 0; // the Converters setting the newest plan was built with
    std::array<int, kBlockSlots> slotCell {};
    std::array<std::atomic<rr_input_mode>, kBlockSlots> wetModes {};
    SyncTables syncTables;
    std::array<std::atomic<uint8_t>, kBlockSlots * kBlockKnobs> syncNotes {};
    std::vector<EnginePair> enginePool;

    std::atomic<ChainPlan*> livePlan { nullptr };
    std::atomic<ChainPlan*> pendingPlan { nullptr };
    std::atomic<ChainPlan*> retiredPlan { nullptr }; // a list the audio thread pushes on
    std::atomic<uint32_t> swapGeneration { 0 };

    Swap swap = Swap::idle;
    int swapPosition = 0;
    int swapFrames = 1;

    MeterBank meters;
    MasterSection master;
    std::chrono::steady_clock::time_point lastMeterPoll = std::chrono::steady_clock::now();

    OutputStage outputStage;
    bool limiterActive = false; // what the audio thread runs, which follows the parameter at a swap
    std::atomic<bool> guardTripped { false };

    double shownBpm = std::numeric_limits<double>::quiet_NaN(); // what the editor last drew
    double hostSampleRate = 0.0;
    int maxHostFrames = 0;
    std::atomic<double> hostTempo { 0.0 };
    bool transportRunning = false;
    bool hostPositionAvailable = false;
    ManualBeats manualBeats;
    std::array<ManualBeats, kBlockSlots> ownBeats; // the counts of the blocks with their own tempo
    BlockTempos slotTempos;
    double hostSeconds = std::numeric_limits<double>::quiet_NaN(); // the project time of the call
};
