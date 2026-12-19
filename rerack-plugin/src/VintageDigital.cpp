#include "VintageDigital.h"

#include "ChainState.h"
#include "HostReset.h"
#include "IPlug_include_in_plug_src.h"
#include "NumberText.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <type_traits>

#if defined(__SSE__)
 #include <xmmintrin.h>
#endif

using namespace iplug;
using namespace igraphics;

#ifdef __GLIBCXX__
// dlclose doesn't reclaim static libstdc++'s emergency exception pool. Never call the host's copy.
namespace __gnu_cxx
{
void __freeres() __attribute__ ((weak, visibility ("hidden")));
}

__attribute__ ((destructor (101))) static void releaseExceptionPool()
{
    if (__gnu_cxx::__freeres)
        __gnu_cxx::__freeres();
}
#endif

static_assert (std::is_same_v<sample, float>, "the libraries process float; build with SAMPLE_TYPE_FLOAT");

namespace
{
constexpr double kSwapFadeSeconds = 0.005;

const char* const kUnplayable = "Cannot process this routing. Passing the input through.";

// Decaying feedback tails would otherwise crawl through slow denormal arithmetic.
class ScopedNoDenormals
{
public:
    ScopedNoDenormals() noexcept
    {
#if defined(__SSE__)
        saved = _mm_getcsr();
        _mm_setcsr (saved | 0x8040u); // FTZ | DAZ
#elif defined(__aarch64__)
        __asm__ __volatile__ ("mrs %0, fpcr" : "=r"(saved));
        __asm__ __volatile__ ("msr fpcr, %0" : : "r"(saved | (UINT64_C (1) << 24)));
#endif
    }

    ~ScopedNoDenormals()
    {
#if defined(__SSE__)
        _mm_setcsr (saved);
#elif defined(__aarch64__)
        __asm__ __volatile__ ("msr fpcr, %0" : : "r"(saved));
#endif
    }

    ScopedNoDenormals (const ScopedNoDenormals&) = delete;
    ScopedNoDenormals& operator= (const ScopedNoDenormals&) = delete;

private:
#if defined(__aarch64__)
    uint64_t saved = 0;
#else
    unsigned saved = 0;
#endif
};

double getParamValue (void* context, int param)
{
    return static_cast<VintageDigital*> (context)->GetParam (param)->Value();
}

void setParamValue (void* context, int param, double value)
{
    static_cast<VintageDigital*> (context)->GetParam (param)->Set (value);
}

// What a slot holds, as a number that differs for any other block.
std::array<int, kBlockSlots> slotBlocks (const ChainGraph& graph)
{
    std::array<int, kBlockSlots> blocks;
    blocks.fill (-1);

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        const GridBlock& block = graph.cells[(std::size_t) cell];
        if (graph.hasEffect (cell) && block.slot >= 0 && block.slot < kBlockSlots)
            blocks[(std::size_t) block.slot] = block.unit * 65536 + block.effect;
    }

    return blocks;
}

void setPresetSync (void* context, int slot, int knob, int note)
{
    static_cast<VintageDigital*> (context)->setSyncNote (slot, knob, note);
}

void setPresetTempo (void* context, int slot, const BlockTempo& tempo)
{
    static_cast<VintageDigital*> (context)->setBlockTempo (slot, tempo);
}
} // namespace

VintageDigital::~VintageDigital()
{
    delete pendingPlan.exchange (nullptr);
    delete livePlan.exchange (nullptr);
    collectRetired();
}

VintageDigital::VintageDigital (const InstanceInfo& info)
    : Plugin (info, MakeConfig (totalParameterCount(), 0))
    , graph (ChainGraph::makeDefault())
{
    slotCell.fill (-1);

    hostSampleRate = 44100.0;
    maxHostFrames = 512;
    swapFrames = std::max (1, (int) std::lround (hostSampleRate * kSwapFadeSeconds));
    outputStage.prepare (hostSampleRate);
    master.prepare (hostSampleRate, maxHostFrames);

    GetParam (kDepopParam)->InitBool ("De-pop", true, "", 0, "", "Off", "On");
    GetParam (kBpmSourceParam)->InitEnum ("BPM Source", kDawBpm, { "Manual", "DAW" });

    for (int slot = 0; slot < kBlockSlots; ++slot)
    {
        for (int knob = 0; knob < kBlockKnobs; ++knob)
        {
            char name[MAX_PARAM_NAME_LEN];
            std::snprintf (name, sizeof (name), "Block %d.%d", slot + 1, knob + 1);

            GetParam (blockKnobParam (slot, knob))
                ->InitDouble (name, 0.0, 0.0, 1.0, 0.0, "", 0, "", IParam::ShapeLinear(),
                              IParam::kUnitCustom,
                              [this, slot, knob] (double value, WDL_String& display) {
                                  display.Set (blockDisplay (slot, knob, value).c_str());
                              });
        }
    }

    GetParam (kLimiterParam)->InitBool ("Limiter", false, "", 0, "", "Off", "On");
    GetParam (kConvertersParam)->InitEnum ("Converters", kStudioConverters, { "Studio", "Live" });

    GetParam (kManualBpmParam)
        ->InitDouble ("Manual BPM", 120.0, kBpmMin, kBpmMax, 0.01, " BPM", 0, "", IParam::ShapeLinear(),
                      IParam::kUnitBPM, [] (double value, WDL_String& display) {
                          char text[32];
                          formatNumber (text, sizeof (text), "%.2f", value);
                          display.Set (text);
                      });

    for (int slot = 0; slot <= kBlockSlots; ++slot)
    {
        const bool isMaster = slot == kBlockSlots;
        const std::string prefix = isMaster ? "Master " : "Block " + std::to_string (slot + 1) + " ";
        for (int control = 0; control < stripControlCount (slot); ++control)
        {
            const std::string name = prefix + stripName (control);
            GetParam (stripLinkParam (slot, control))
                ->InitBool ((name + " Link").c_str(), true, "", 0, "", "Off", "On");
            for (int ch = 0; ch < 2; ++ch)
                GetParam (stripParam (slot, control, ch))
                    ->InitDouble ((name + (ch ? " R" : " L")).c_str(),
                                  stripValue (StripSettings {}, control), stripMin (control),
                                  stripMax (control), 0.01, "", 0, "", IParam::ShapeLinear(),
                                  control == kStripMix ? IParam::kUnitPercentage : IParam::kUnitDB,
                                  [control] (double value, WDL_String& display) {
                                      display.Set (formatStrip (control, value).c_str());
                                  });
        }
    }

    GetParam (kSongLockParam)->InitBool ("Song Lock", true, "", 0, "", "Off", "On");
    GetParam (kLatencyModeParam)->InitEnum ("Latency", kLatencyFollow, { "Follow graph", "Fixed" });
    GetParam (kFixedLatencyParam)
        ->InitDouble ("Fixed Latency", kFixedLatencyDefault, kFixedLatencyMin, kFixedLatencyMax, 0.1,
                      "ms", 0, "", IParam::ShapeLinear(), IParam::kUnitMilliseconds,
                      [] (double value, WDL_String& display) {
                          display.Set (formatFixedLatency (value).c_str());
                      });

    SetTailSize (kTailInfinite);

    processContextRequirements.needTempo().needProjectTimeMusic().needTransportState();

    mMakeGraphicsFunc = [this] {
        return MakeGraphics (*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS,
                             GetScaleForScreen (PLUG_WIDTH, PLUG_HEIGHT));
    };

    mLayoutFunc = [this] (IGraphics* graphics) { layoutEditor (*graphics); };
}

const ChainGraph& VintageDigital::getGraph() const
{
    return graph;
}

const rr_channels* VintageDigital::wetChannels (int cell) const
{
    if (! graph.hasEffect (cell))
        return nullptr;
    const auto& block = graph.cells[static_cast<std::size_t> (cell)];
    const auto context = getEngineContext (block.unit, hostSampleRate);
    std::array<int, kMaxKnobs> values {};
    readKnobValues (block.slot, block.unit, block.effect,
                    tempoOf (slotTempos.at (block.slot), currentBpm()), values);
    return getDevice (block.unit).channels (deviceEffectIndex (block.unit, block.effect),
                                             values.data(), context.sample_rate);
}

const GridBlock* VintageDigital::blockAtSlot (int slot) const
{
    if (slot < 0 || slot >= kBlockSlots)
        return nullptr;

    const int cell = slotCell[(std::size_t) slot];
    return graph.hasEffect (cell) ? &graph.cells[(std::size_t) cell] : nullptr;
}

ChainParams VintageDigital::chainParams()
{
    return { this, NParams(), getParamValue, setParamValue };
}

int VintageDigital::knobLink (int slot, const EffectInfo& info, int knob) const
{
    const int link = info.knobs[knob].link;
    if (link < 0 || link >= info.knobCount)
        return 0;

    return knobRaw (info.knobs[link], GetParam (blockKnobParam (slot, link))->Value());
}

std::string VintageDigital::blockDisplay (int slot, int knob, double normalized) const
{
    const auto* block = blockAtSlot (slot);
    if (! block)
        return "-";

    const EffectInfo& info = getEffectInfo (block->unit, block->effect);
    if (knob < 0 || knob >= info.knobCount)
        return "-";

    const KnobDef& knobDef = info.knobs[knob];
    if (knobDef.fixed)
        return "-";

    return formatKnobValue (knobDef, knobRaw (knobDef, normalized), knobLink (slot, info, knob));
}

void VintageDigital::updateSlotCells()
{
    slotCell.fill (-1);

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! graph.hasEffect (cell))
            continue;

        const int slot = graph.cells[(std::size_t) cell].slot;
        if (slot >= 0 && slot < kBlockSlots)
        {
            slotCell[(std::size_t) slot] = cell;
            wetModes[(std::size_t) slot].store (graph.cells[(std::size_t) cell].wetMode,
                                                std::memory_order_relaxed);
        }
    }
}

void VintageDigital::applySlotDefaults (const ChainGraph& next)
{
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! next.hasEffect (cell))
            continue;

        const GridBlock& block = next.cells[(std::size_t) cell];
        const bool kept = graph.hasEffect (cell)
                          && graph.cells[(std::size_t) cell].unit == block.unit
                          && graph.cells[(std::size_t) cell].effect == block.effect
                          && graph.cells[(std::size_t) cell].slot == block.slot;
        if (kept)
            continue;

        const EffectInfo& info = getEffectInfo (block.unit, block.effect);

        for (int knob = 0; knob < kBlockKnobs; ++knob)
        {
            const double value = knob < info.knobCount
                                     ? knobNormalized (info.knobs[knob], info.knobs[knob].def)
                                     : 0.0;
            GetParam (blockKnobParam (block.slot, knob))->Set (value);
            syncNotes[(std::size_t) (block.slot * kBlockKnobs + knob)].store (
                0, std::memory_order_release);
        }

        chainParams().setStrip (block.slot, defaultStereoStrip (block.unit, block.effect));
    }
}

SyncView VintageDigital::syncView (int slot, int knob) const
{
    SyncView view;
    const auto* block = blockAtSlot (slot);
    if (! block || knob < 0 || knob >= kBlockKnobs)
        return view;

    view.note = syncNotes[(std::size_t) (slot * kBlockKnobs + knob)].load (std::memory_order_acquire);
    const SyncTable* table = view.note != 0 ? syncTables.find (block->unit, block->effect, knob) : nullptr;
    const double beatMs = beatMsOf (tempoOf (blockTempo (slot), currentBpm()));
    if (table == nullptr || std::isnan (beatMs))
        return view;

    const EffectInfo& info = getEffectInfo (block->unit, block->effect);
    view.raw = table->rawFor (view.note, beatMs, knobLink (slot, info, knob), view.clamped);
    view.timed = true;
    return view;
}

bool VintageDigital::setSyncNote (int slot, int knob, int note)
{
    const auto* block = blockAtSlot (slot);
    if (! block || knob < 0 || knob >= kBlockKnobs || note < 0 || note > kSyncNotes)
        return false;

    if (note != 0 && syncTables.ensure (block->unit, block->effect, knob) == nullptr)
        return false;

    // The table is published before the note that needs it.
    syncNotes[(std::size_t) (slot * kBlockKnobs + knob)].store ((uint8_t) note,
                                                                std::memory_order_release);
    return true;
}

BlockTempo VintageDigital::blockTempo (int slot) const
{
    return slotTempos.at (slot);
}

bool VintageDigital::setBlockTempo (int slot, const BlockTempo& tempo)
{
    if (! blockAtSlot (slot))
        return false;

    slotTempos.set (slot, tempo);
    return true;
}

TempoSettings VintageDigital::tempoSettings() const
{
    TempoSettings settings;
    for (int slot = 0; slot < kBlockSlots; ++slot)
        settings.slots[(std::size_t) slot] = slotTempos.at (slot);

    return settings;
}

TempoReport VintageDigital::tempoReport (int slot, int knob) const
{
    const auto* block = blockAtSlot (slot);
    if (! block || knob < 0 || knob >= getEffectInfo (block->unit, block->effect).knobCount)
        return {};

    std::array<int, kMaxKnobs> values {};
    const double beatMs = readKnobValues (slot, block->unit, block->effect,
                                          tempoOf (blockTempo (slot), currentBpm()), values);
    const auto context = getEngineContext (block->unit, hostSampleRate);
    return tempoReportOf (block->unit, block->effect, context, values.data(), beatMs, knob);
}

SyncSettings VintageDigital::syncSettings() const
{
    SyncSettings settings;
    for (int slot = 0; slot < kBlockSlots; ++slot)
        for (int knob = 0; knob < kBlockKnobs; ++knob)
            settings.note[(std::size_t) slot][(std::size_t) knob] =
                syncNotes[(std::size_t) (slot * kBlockKnobs + knob)].load (std::memory_order_acquire);

    return settings;
}

void VintageDigital::applySyncSettings (const SyncSettings& settings)
{
    for (int slot = 0; slot < kBlockSlots; ++slot)
        for (int knob = 0; knob < kBlockKnobs; ++knob)
            if (! setSyncNote (slot, knob, settings.note[(std::size_t) slot][(std::size_t) knob]))
                syncNotes[(std::size_t) (slot * kBlockKnobs + knob)].store (
                    0, std::memory_order_release);
}

void VintageDigital::resetMetersOf (const ChainGraph& next)
{
    const auto before = slotBlocks (graph);
    const auto after = slotBlocks (next);

    for (int slot = 0; slot < kBlockSlots; ++slot)
        if (before[(std::size_t) slot] != after[(std::size_t) slot])
            meters.reset (slot);
}

void VintageDigital::updateParamDetails()
{
    // iPlug2 caps the parameter name at 31 characters; the host reads the title.
    for (int slot = 0; slot < kBlockSlots; ++slot)
    {
        const int cell = slotCell[(std::size_t) slot];
        const bool used = cell >= 0;
        const EffectInfo* info = nullptr;

        if (used)
            info = &getEffectInfo (graph.cells[(std::size_t) cell].unit,
                                   graph.cells[(std::size_t) cell].effect);

        const auto setTitle = [this] (int param, const std::string& title) {
            const auto tag = static_cast<Steinberg::Vst::ParamID> (param);
            if (auto* parameter = parameters.getParameter (tag))
            {
                Steinberg::UString (parameter->getInfo().title,
                                    str16BufferSize (Steinberg::Vst::String128))
                    .fromAscii (title.c_str());
            }
        };

        for (int knob = 0; knob < kBlockKnobs; ++knob)
        {
            std::string title;
            if (! used)
                title = "Spare slot " + std::to_string (slot + 1) + "." + std::to_string (knob + 1);
            else if (knob < info->knobCount && ! info->knobs[knob].fixed)
                title = cellName (cell) + " " + info->name + ": " + info->knobs[knob].name;
            else
                title = cellName (cell) + " spare " + std::to_string (knob + 1);

            setTitle (blockKnobParam (slot, knob), title);
        }

        const std::string prefix = used ? cellName (cell) + " " + info->name + ": "
                                        : "Spare slot " + std::to_string (slot + 1) + " ";
        for (int control = 0; control < kStripControls; ++control)
        {
            const auto title = prefix + stripName (control);
            setTitle (stripParam (slot, control, 0), title + " L");
            setTitle (stripParam (slot, control, 1), title + " R");
            setTitle (stripLinkParam (slot, control), title + " Link");
        }
    }

    for (int param = 0; param < NParams(); ++param)
    {
        const auto tag = static_cast<Steinberg::Vst::ParamID> (param);
        if (auto* parameter = parameters.getParameter (tag))
            parameter->setNormalized (GetParam (param)->GetNormalized());
    }

    if (auto* handler = GetComponentHandler())
        handler->restartComponent (Steinberg::Vst::kParamTitlesChanged
                                   | Steinberg::Vst::kParamValuesChanged);
}

bool VintageDigital::setGraph (const ChainGraph& next)
{
    if (graph == next)
        return true;

    // Swapping plans would fade the dry path and reset unrelated delay lines.
    const bool rebuild = ! graph.samePlan (next);
    if (! commitGraph (next))
        return false;

    if (rebuild)
    {
        installPlan (compilePlan (graph, true), false);
        graphChanged();
    }
    else
    {
        refreshEditor();
        markDirty();
    }

    return true;
}

bool VintageDigital::commitGraph (const ChainGraph& next)
{
    if (! next.isValid())
        return false;

    if (graph == next)
        return true;

    checkSelection (next);

    collectRetired();
    collectEngines();

    // A new or changed block starts from its effect's defaults, before its engine is prepared.
    applySlotDefaults (next);
    resetMetersOf (next);

    graph = next;
    setEditorStatus ({});
    updateSlotCells();
    for (int slot = 0; slot < kBlockSlots; ++slot)
        if (slotCell[(std::size_t) slot] < 0)
            slotTempos.set (slot, {});
    return true;
}

void VintageDigital::graphChanged()
{
    updateParamDetails();
    refreshEditor();
    markDirty();
}

std::unique_ptr<ChainPlan> VintageDigital::compilePlan (const ChainGraph& source, bool reuseEngines)
{
    paddedFrames = fixedLatencyFrames();
    plannedConverters = GetParam (kConvertersParam)->Int();

    std::vector<PlanBlockSpec> specs;
    specs.reserve ((std::size_t) kBlockSlots);

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! source.hasEffect (cell))
            continue;

        const GridBlock& block = source.cells[(std::size_t) cell];
        auto& spec = specs.emplace_back (cell, block);
        spec.meter = meters.meter (block.slot);
        if (! resolveEngines (spec, reuseEngines))
            return nullptr;
    }

    auto plan = std::make_unique<ChainPlan>();
    const ConverterMode mode =
        plannedConverters == kLiveConverters ? ConverterMode::live : ConverterMode::studio;

    if (! plan->build (source, hostSampleRate, maxHostFrames, specs, mode))
    {
        // An unbuilt plan passes its input on, and takes the place of one that plays another graph.
        unplayable = hostSampleRate > 0.0;
        if (! unplayable)
            return nullptr;

        reportUnplayable();
        return std::make_unique<ChainPlan>();
    }

    // Back to the hint: the line that said the graph cannot play no longer holds.
    if (unplayable)
        setEditorStatus ({});

    unplayable = false;

    if (paddedFrames > 0)
    {
        const int total = plan->graphLatency()
                          + (GetParam (kLimiterParam)->Bool() ? outputStage.lookahead() : 0);
        if (total > paddedFrames)
            setEditorStatus ("Fixed latency is " + formatFixedLatency (GetParam (kFixedLatencyParam)->Value())
                             + " but this graph needs " + std::to_string (total)
                             + " samples, so that is what the plugin reports");

        plan->padTo (paddedFrames);
    }

    for (ChainPlan::Block& block : plan->blocks())
    {
        readBlock (block, currentBpm());
        block.strip = readStrip (block.slot);
        block.setStripTargets (false);
    }

    return plan;
}

bool VintageDigital::resolveEngines (PlanBlockSpec& spec, bool reuse)
{
    if (reuse)
    {
        // A preset may have replaced an effect with a fresh engine of the same type.
        for (const ChainPlan* plan : { pendingPlan.load (std::memory_order_acquire),
                                       livePlan.load (std::memory_order_acquire) })
        {
            if (plan == nullptr)
                continue;

            for (const ChainPlan::Block& block : plan->blocks())
            {
                if (block.slot != spec.slot || block.unit != spec.unit
                    || block.effect != spec.effect)
                    continue;

                spec.engine = block.engine;
                spec.shadow = block.shadow;
                return true;
            }
        }
    }

    // A fresh object leaves the engine a live plan is fading out of untouched.
    EnginePair pair;
    pair.engine = createEffectEngine (spec.unit, spec.effect);
    pair.shadow = createEffectEngine (spec.unit, spec.effect);
    if (! pair.engine || ! pair.shadow)
        return false;

    // The tempo its first block runs at, so the engine does not start with an update.
    std::array<int, kMaxKnobs> values {};
    const double bpm = tempoOf (slotTempos.at (spec.slot), currentBpm());
    const double beatMs = readKnobValues (spec.slot, spec.unit, spec.effect, bpm, values);

    const auto context = getEngineContext (spec.unit, hostSampleRate);
    pair.engine->prepare (context, values.data(), beatMs);
    pair.shadow->prepare (context, values.data(), beatMs);

    enginePool.push_back (std::move (pair));
    spec.engine = enginePool.back().engine.get();
    spec.shadow = enginePool.back().shadow.get();
    return true;
}

void VintageDigital::reportUnplayable()
{
    if (unplayable)
        setEditorStatus (kUnplayable);
}

void VintageDigital::collectRetired()
{
    ChainPlan* plan = retiredPlan.exchange (nullptr, std::memory_order_acq_rel);

    while (plan != nullptr)
    {
        ChainPlan* const next = plan->nextRetired;
        delete plan;
        plan = next;
    }
}

bool VintageDigital::engineInUse (IEngine* engine) const
{
    for (const ChainPlan* plan : { livePlan.load (std::memory_order_acquire),
                                   pendingPlan.load (std::memory_order_acquire) })
    {
        if (plan == nullptr)
            continue;

        for (const ChainPlan::Block& block : plan->blocks())
            if (block.engine == engine)
                return true;
    }

    return false;
}

void VintageDigital::collectEngines()
{
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        // The audio thread brackets its plan pointers with this counter, so a stable reading means
        // the set of engines the plans reference did not change while it was scanned.
        const uint32_t before = swapGeneration.load (std::memory_order_acquire);
        bool anyUnused = false;

        for (const EnginePair& pair : enginePool)
            anyUnused = anyUnused || ! engineInUse (pair.engine.get());

        if (! anyUnused)
            return;

        std::vector<bool> unused (enginePool.size(), false);
        for (std::size_t i = 0; i < enginePool.size(); ++i)
            unused[i] = ! engineInUse (enginePool[i].engine.get());

        // An odd count was read inside a swap, where a plan sits in neither pointer.
        if ((before & 1u) != 0 || swapGeneration.load (std::memory_order_acquire) != before)
            continue;

        for (std::size_t i = enginePool.size(); i-- > 0;)
            if (unused[i])
                enginePool.erase (enginePool.begin() + (std::ptrdiff_t) i);

        return;
    }
}

double VintageDigital::currentBpm() const
{
    const double hostBpm = hostTempo.load (std::memory_order_relaxed);
    return blockBpm (GetParam (kBpmSourceParam)->Int() == kManualBpm,
                     GetParam (kManualBpmParam)->Value(), hostBpm);
}

void VintageDigital::setManualBpm (double bpm)
{
    if (GetParam (kBpmSourceParam)->Int() != kManualBpm)
        writeParamFromUI (kBpmSourceParam, GetParam (kBpmSourceParam)->ToNormalized (kManualBpm));

    writeParamFromUI (kManualBpmParam, GetParam (kManualBpmParam)->ToNormalized (bpm));
}

bool VintageDigital::dawTempoActive() const
{
    return hostTempo.load (std::memory_order_relaxed) > 0.0
           && GetParam (kBpmSourceParam)->Int() == kDawBpm;
}

void VintageDigital::installPlan (std::unique_ptr<ChainPlan> plan, bool immediate)
{
    if (! plan)
        plan = std::make_unique<ChainPlan>();
    const int latency = plan->latency();
    const int limited = std::max (latency, plan->graphLatency() + outputStage.lookahead());
    // A longer fixed budget must be able to read input from before the plan swap.
    const int history = (int) std::ceil (hostSampleRate * kFixedLatencyMax / 1000.0);
    plan->prepareBypass (std::max (history, limited), maxHostFrames);
    if (immediate && limiterActive)
        plan->setLookahead (outputStage.lookahead());
    ChainPlan* next = plan.release();

    if (immediate)
    {
        delete pendingPlan.exchange (nullptr, std::memory_order_acq_rel);
        delete livePlan.exchange (next, std::memory_order_acq_rel);
    }
    else
    {
        delete pendingPlan.exchange (next, std::memory_order_acq_rel);
    }

    plannedLatency.store (latency, std::memory_order_release);
    plannedLimitedLatency.store (limited, std::memory_order_release);
    if (immediate)
        activeLatency.store (limiterActive ? limited : latency, std::memory_order_release);
    updateLatency();
}

int VintageDigital::fixedLatencyFrames() const
{
    if (GetParam (kLatencyModeParam)->Int() != kLatencyFixed)
        return 0;

    return (int) std::lround (GetParam (kFixedLatencyParam)->Value() * hostSampleRate / 1000.0);
}

Steinberg::uint32 PLUGIN_API VintageDigital::getLatencySamples()
{
    if (processing.load (std::memory_order_acquire))
        return (Steinberg::uint32) activeLatency.load (std::memory_order_acquire);

    const auto& planned = GetParam (kLimiterParam)->Bool() ? plannedLimitedLatency : plannedLatency;
    return (Steinberg::uint32) planned.load (std::memory_order_acquire);
}

void VintageDigital::updateLatency()
{
    // iPlug's SetLatency also resizes its bypass buffer while audio may be using it.
    // Our delay belongs to the plan, and only the main thread notifies the host.
    const int latency = (int) getLatencySamples();
    if (latency != notifiedLatency && GetComponentHandler())
    {
        notifiedLatency = latency;
        GetComponentHandler()->restartComponent (Steinberg::Vst::kLatencyChanged);
    }
}

void VintageDigital::activatePending() noexcept
{
    swapPlans();
    auto* plan = livePlan.load (std::memory_order_acquire);
    limiterActive = GetParam (kLimiterParam)->Bool();
    const int lookahead = limiterActive ? outputStage.lookahead() : 0;
    if (plan)
        plan->setLookahead (lookahead);
    outputStage.reset();
    activeLatency.store ((plan ? plan->latency() : 0) + lookahead, std::memory_order_release);
}

Steinberg::tresult PLUGIN_API VintageDigital::setupProcessing (Steinberg::Vst::ProcessSetup& setup)
{
    // iPlug sizes the scratch buffers before OnReset gets a chance to check the setup.
    if (! std::isfinite (setup.sampleRate) || setup.sampleRate < 1000.0 || setup.sampleRate > 1536000.0
        || setup.maxSamplesPerBlock <= 0 || setup.maxSamplesPerBlock > (1 << 20))
        return Steinberg::kInvalidArgument;
    return Plugin::setupProcessing (setup);
}

Steinberg::tresult PLUGIN_API VintageDigital::setProcessing (Steinberg::TBool state)
{
    if (state && (pendingPlan.load (std::memory_order_acquire)
                  || limiterActive != GetParam (kLimiterParam)->Bool()))
    {
        activatePending();
        master.setSettings (readStrip (kBlockSlots), false);
        swap = Swap::idle;
        swapPosition = 0;
    }
    processing.store (state != 0, std::memory_order_release);
    return Plugin::setProcessing (state);
}

bool VintageDigital::loadPreset (const Preset& preset, std::string& error)
{
    const auto setGraphOf = [] (void* context, const ChainGraph& next) {
        return static_cast<VintageDigital*> (context)->commitGraph (next);
    };
    const PresetHost host { this, setGraphOf, chainParams(), setPresetSync, setPresetTempo };
    if (! applyPreset (preset, host, error))
        return false;

    // Prepare from the complete preset, not the slot defaults that preceded its knobs.
    collectRetired();
    collectEngines();
    installPlan (compilePlan (graph, false), false);
    graphChanged();
    return true;
}

void VintageDigital::OnReset()
{
    const double rate = GetSampleRate() > 0.0 ? GetSampleRate() : 44100.0;
    const int frames = std::max (1, GetBlockSize());
    const bool changed = ! resetKeepsPlan (hostSampleRate, maxHostFrames, rate, frames);
    const bool planned = livePlan.load (std::memory_order_acquire) != nullptr
                         || pendingPlan.load (std::memory_order_acquire) != nullptr;

    // setupProcessing and setProcessing (false) both end here, and a host may send the second from
    // its audio thread, where nothing may be built or freed. At the rate and block size the plan
    // was built for, nothing is reset: not its converters, lines and engines, and not the
    // output stage, so a tail that rings across the reset carries on without a step.
    if (! changed && planned)
        return;

    if (changed)
    {
        hostSampleRate = rate;
        maxHostFrames = frames;
        swapFrames = std::max (1, (int) std::lround (rate * kSwapFadeSeconds));
        outputStage.prepare (rate);
    }

    collectRetired();

    // A rate change needs engines prepared at the new rate, so it starts them over.
    limiterActive = GetParam (kLimiterParam)->Bool();
    installPlan (compilePlan (graph, ! changed), true);

    swap = Swap::idle;
    swapPosition = 0;
    outputStage.reset();
    master.prepare (rate, frames);
    master.setSettings (readStrip (kBlockSlots), false);

    collectEngines();
    updateLatency();
}

void VintageDigital::OnIdle()
{
    collectRetired();

    // The padding and the converters are part of the plan, so a change of either builds the plan
    // again and swaps it in with a fade. Polled, because the host may set a parameter from the
    // audio thread.
    if (fixedLatencyFrames() != paddedFrames
        || GetParam (kConvertersParam)->Int() != plannedConverters)
    {
        collectEngines();
        installPlan (compilePlan (graph, true), false);
    }

    updateLatency();

    // A synced knob's value box follows the tempo.
    if (editor)
    {
        const double bpm = currentBpm();
        if (bpm != shownBpm && ! (std::isnan (bpm) && std::isnan (shownBpm)))
        {
            shownBpm = bpm;
            refreshEditor();
        }
    }

    if (guardTripped.exchange (false, std::memory_order_relaxed))
        setEditorStatus ("Output muted: a sample was not a finite number, so the chain was reset");

    const auto now = std::chrono::steady_clock::now();
    const float seconds = std::min (0.25f, std::chrono::duration<float> (now - lastMeterPoll).count());
    lastMeterPoll = now;

    if (meters.poll (seconds))
        refreshEditor();
}

void VintageDigital::OnRestoreState()
{
    Plugin::OnRestoreState();

    collectRetired();
    collectEngines();

    for (int slot = 0; slot < kBlockSlots; ++slot)
        meters.reset (slot);

    updateSlotCells();
    installPlan (compilePlan (graph, false), false);
    updateParamDetails();

    if (editor)
    {
        setPresetLabel ({});
        setEditorStatus ("");
        refreshEditor();
    }
}

void VintageDigital::OnParamChangeUI (int, EParamSource)
{
    if (editor)
        refreshEditor();
}

double VintageDigital::readKnobValues (int slot, int unit, int effect, double bpm,
                                       std::array<int, kMaxKnobs>& values) const
{
    const EffectInfo& info = getEffectInfo (unit, effect);

    for (int knob = 0; knob < info.knobCount; ++knob)
        values[(std::size_t) knob] = engineKnobRaw (info.knobs[knob],
                                                    GetParam (blockKnobParam (slot, knob))->Value());

    // The beat the block runs at, which its synced knobs and its library's beat field take.
    const double beatMs = beatMsOf (bpm);

    std::array<uint8_t, kBlockKnobs> notes {};
    for (int knob = 0; knob < info.knobCount; ++knob)
        notes[(std::size_t) knob] = syncNotes[(std::size_t) (slot * kBlockKnobs + knob)].load (
            std::memory_order_acquire);

    applySyncNotes (syncTables, unit, effect, notes.data(), beatMs, values.data());
    return beatMs;
}

StereoStrip VintageDigital::readStrip (int slot) const
{
    StereoStrip strip;
    const int count = stripControlCount (slot);
    for (int control = 0; control < count; ++control)
    {
        strip.linked[(std::size_t) control] = GetParam (stripLinkParam (slot, control))->Bool();
        for (int ch = 0; ch < 2; ++ch)
            setStripValue (strip.channels[(std::size_t) ch], control,
                           GetParam (stripParam (slot, control, ch))->Value());
    }
    return strip;
}

void VintageDigital::readBlock (ChainPlan::Block& block, double rackBpm) const
{
    block.wetMode = wetModes[(std::size_t) block.slot].load (std::memory_order_relaxed);
    block.bpm = tempoOf (slotTempos.at (block.slot), rackBpm);
    block.beatMs = readKnobValues (block.slot, block.unit, block.effect, block.bpm, block.values);
}

ChainPlan* VintageDigital::acquireLive() noexcept
{
    ChainPlan* plan = livePlan.load (std::memory_order_acquire);
    if (plan != nullptr || pendingPlan.load (std::memory_order_acquire) == nullptr)
        return plan;

    // Nothing plays yet, so the first plan needs no fade.
    activatePending();
    return livePlan.load (std::memory_order_acquire);
}

void VintageDigital::swapPlans() noexcept
{
    // Bracket the plan pointers so a main-thread scan can tell a swap did not fall inside it.
    swapGeneration.fetch_add (1, std::memory_order_acq_rel);

    ChainPlan* previous = livePlan.load (std::memory_order_acquire);
    ChainPlan* next = pendingPlan.exchange (nullptr, std::memory_order_acq_rel);

    if (next != nullptr)
    {
        if (previous)
            next->takeHistory (*previous);
        livePlan.store (next, std::memory_order_release);

        // Pushed rather than stored: the main thread may not have collected the last one yet.
        if (previous != nullptr)
        {
            previous->nextRetired = retiredPlan.load (std::memory_order_relaxed);
            while (! retiredPlan.compare_exchange_weak (previous->nextRetired, previous,
                                                        std::memory_order_release,
                                                        std::memory_order_relaxed))
            {
            }
        }
    }

    swapGeneration.fetch_add (1, std::memory_order_acq_rel);
}

void VintageDigital::updateSwap() noexcept
{
    const bool planChange = livePlan.load (std::memory_order_relaxed) != nullptr
                            && pendingPlan.load (std::memory_order_relaxed) != nullptr;

    if (swap == Swap::idle && (planChange || GetParam (kLimiterParam)->Bool() != limiterActive))
    {
        swap = Swap::out;
        swapPosition = 0;
    }
}

void VintageDigital::applySwapFade (float* left, float* right, int frames) noexcept
{
    if (swap == Swap::idle)
        return;

    for (int i = 0; i < frames; ++i)
    {
        const float position = (float) std::min (swapPosition, swapFrames);
        const float gain = swap == Swap::out ? 1.0f - position / (float) swapFrames
                                             : position / (float) swapFrames;
        left[i] *= gain;
        right[i] *= gain;

        if (swapPosition < swapFrames)
            ++swapPosition;
    }

    if (swap == Swap::in && swapPosition >= swapFrames)
        swap = Swap::idle;
}

bool VintageDigital::AutomationLane::advance() noexcept
{
    while (index < queue->getPointCount())
        if (queue->getPoint (index++, offset, value) == Steinberg::kResultTrue
            && offset >= 0 && std::isfinite (value))
        {
            value = std::clamp (value, 0.0, 1.0);
            return true;
        }
    return false;
}

int VintageDigital::applyAutomation (int offset, int frames) noexcept
{
    int next = frames;
    for (std::size_t i = 0; i < lanes;)
    {
        auto& lane = automation[i];
        const auto id = lane.queue->getParameterId();
        const bool reached = ! frames || lane.offset <= offset;
        if (! reached)
        {
            next = std::min (next, lane.offset);
            ++i;
            if (! lane.continuous || lane.previousValue == lane.value)
                continue;

            // VST3 may send only the endpoint of a ramp. Sample its slope at control
            // rate so a long ramp doesn't run the entire rack one frame at a time.
            next = std::min (next, offset + 16);
            const double fraction = (offset - lane.previousOffset)
                                    / ((double) lane.offset - lane.previousOffset);
            GetParam ((int) id)->SetNormalized (lane.previousValue + fraction * (lane.value - lane.previousValue));
            OnParamChange ((int) id, kHost, offset);
            continue;
        }

        if (id == kBypassParam)
            hostBypass.store (lane.value > 0.5, std::memory_order_relaxed);
        else
        {
            GetParam ((int) id)->SetNormalized (lane.value);
            OnParamChange ((int) id, kHost, offset);
        }
        lane.previousOffset = lane.offset;
        lane.previousValue = lane.value;
        if (! lane.advance())
            lane = automation[--lanes];
    }
    return next;
}

void VintageDigital::ProcessBlock (sample** inputs, sample** outputs, int nFrames)
{
    if (nFrames <= 0)
        return;

    const ScopedNoDenormals noDenormals;

    float* left = outputs[0];
    float* right = outputs[1];
    const std::size_t bytes = (std::size_t) nFrames * sizeof (float);

    if (IsChannelConnected (ERoute::kInput, 0))
        std::memmove (left, inputs[0], bytes);
    else
        std::memset (left, 0, bytes);
    std::memmove (right, IsChannelConnected (ERoute::kInput, 1) ? inputs[1] : left, bytes);

    zeroNonFinite (left, nFrames);
    zeroNonFinite (right, nFrames);

    for (int offset = 0; offset < nFrames;)
    {
        int end = applyAutomation (offset, nFrames);
        updateSwap();
        // Swap at the end of the fade, not at the next host buffer boundary.
        if (swap != Swap::idle)
            end = std::min (end, offset + (swapFrames - swapPosition));
        renderRange (left + offset, right + offset, offset, end - offset);
        offset = end;
    }
}

void VintageDigital::renderRange (float* left, float* right, int offset, int nFrames)
{
    ChainPlan* plan = acquireLive();

    if (plan != nullptr)
    {
        plan->captureInput (left, right, nFrames);
        const double bpm = currentBpm();
        const bool dawTempo = dawTempoActive();
        const bool depop = GetParam (kDepopParam)->Bool();

        for (ChainPlan::Block& block : plan->blocks())
        {
            if (block.bypass)
                continue;

            readBlock (block, bpm);
            block.updateKnobs (depop);

            block.strip = readStrip (block.slot);
            block.setStripTargets (true);
        }

        ChainPlan::SongPosition song;
        song.playing = transportRunning && GetParam (kSongLockParam)->Bool();
        song.hostRate = hostSampleRate;
        const double elapsed = offset / hostSampleRate;
        song.seconds = hostSeconds + elapsed;
        song.bpm = bpm;

        // The beats a block follows the rack with: the host's count with its tempo, else the
        // project time at the manual one.
        if (dawTempo || ! song.playing)
            manualBeats.reset();

        if (dawTempo && hostPositionAvailable)
            song.beats = GetPPQPos() + elapsed * bpm / 60.0;
        else if (! dawTempo && song.playing)
            song.beats = manualBeats.at (song.seconds, bpm, nFrames, hostSampleRate);

        // A block with its own tempo counts its own beats: project time at its BPM from the song
        // start, carried across an Own BPM change the way the manual count carries one.
        for (ChainPlan::Block& block : plan->blocks())
        {
            const BlockTempo tempo = slotTempos.at (block.slot);
            block.songBeats = std::numeric_limits<double>::quiet_NaN();

            if (! tempo.own || ! song.playing)
            {
                ownBeats[(std::size_t) block.slot].reset();
                continue;
            }

            if (! block.bypass)
                block.songBeats = ownBeats[(std::size_t) block.slot].at (
                    song.seconds, tempoOf (tempo, bpm), nFrames, hostSampleRate);
        }

        plan->alignToSong (song, nFrames);
    }

    master.setSettings (readStrip (kBlockSlots), true);
    master.process (plan, left, right, nFrames, meters.meter (MeterBank::kMaster)->in);

    if (outputStage.process (left, right, nFrames, limiterActive))
    {
        if (plan != nullptr)
            plan->reset();

        guardTripped.store (true, std::memory_order_relaxed);
    }

    applySwapFade (left, right, nFrames);
    if (hostBypass.load (std::memory_order_relaxed) && plan)
        plan->readBypass (left, right, nFrames, limiterActive ? outputStage.lookahead() : 0);
    meters.meter (MeterBank::kMaster)->out.note (peakOf (left, nFrames), peakOf (right, nFrames));

    if (swap == Swap::out && swapPosition >= swapFrames)
    {
        activatePending();
        swap = Swap::in;
        swapPosition = 0;
    }
}

Steinberg::tresult PLUGIN_API VintageDigital::process (Steinberg::Vst::ProcessData& data)
{
    using Steinberg::Vst::ProcessContext;
    if (data.numSamples < 0 || data.numSamples > maxHostFrames)
        return Steinberg::kInvalidArgument;

    const bool inputActive = ! audioInputs.empty() && audioInputs[0]->isActive();
    const bool outputActive = ! audioOutputs.empty() && audioOutputs[0]->isActive();
    const auto validBus = [&] (int count, const Steinberg::Vst::AudioBusBuffers* bus, bool active) {
        if (! count)
            return true;
        if (count != 1 || ! bus || bus->numChannels < 0 || bus->numChannels > 2)
            return false;
        if (! active)
            return true;
        for (int ch = 0; ch < bus->numChannels; ++ch)
            if (data.symbolicSampleSize == Steinberg::Vst::kSample32
                    ? ! bus->channelBuffers32 || ! bus->channelBuffers32[ch]
                    : ! bus->channelBuffers64 || ! bus->channelBuffers64[ch])
                return false;
        return true;
    };
    if (data.numSamples && (data.symbolicSampleSize != processSetup.symbolicSampleSize
                            || ! validBus (data.numInputs, data.inputs, inputActive)
                            || ! validBus (data.numOutputs, data.outputs, outputActive)))
        return Steinberg::kInvalidArgument;

    lanes = 0;
    if (auto* changes = data.inputParameterChanges)
    {
        const int count = changes->getParameterCount();
        for (int i = 0; i < count && lanes < automation.size(); ++i)
        {
            auto& lane = automation[lanes];
            lane.queue = changes->getParameterData (i);
            lane.index = 0;
            if (lane.queue)
            {
                const auto id = lane.queue->getParameterId();
                if ((id == kBypassParam || id < (unsigned) NParams()) && lane.advance())
                {
                    lane.continuous = id != kBypassParam && id != kFixedLatencyParam
                                      && GetParam ((int) id)->Type() == IParam::kTypeDouble;
                    lane.previousOffset = -1;
                    lane.previousValue = lane.continuous ? GetParam ((int) id)->GetNormalized() : 0.0;
                    ++lanes;
                }
            }
        }
    }

    if (! data.numSamples || ! outputActive || ! data.numOutputs || ! data.outputs[0].numChannels)
    {
        applyAutomation (0, 0);
        return Steinberg::kResultOk;
    }

    // iPlug's time info is audio-thread-only and retains the last non-null context.
    const auto* transport = data.processContext;
    const bool validBpm = transport && (transport->state & ProcessContext::kTempoValid)
                          && std::isfinite (transport->tempo) && transport->tempo > 0.0;
    hostTempo.store (validBpm ? transport->tempo : 0.0, std::memory_order_relaxed);
    transportRunning = transport && (transport->state & ProcessContext::kPlaying);
    hostPositionAvailable = transport && (transport->state & ProcessContext::kProjectTimeMusicValid)
                            && std::isfinite (transport->projectTimeMusic);

    // The project's sample count, which a host always fills in, is the position in the time the
    // units' LFOs keep; beats would need the tempo integrated over any tempo changes.
    hostSeconds = transport != nullptr && hostSampleRate > 0.0
                      ? (double) transport->projectTimeSamples / hostSampleRate
                      : std::numeric_limits<double>::quiet_NaN();
    PrepareProcessContext (data, processSetup);
    auto audio = data;
    if (! inputActive)
        audio.numInputs = 0;
    if (! audio.numInputs)
        SetChannelConnections (ERoute::kInput, 0, MaxNChannels (ERoute::kInput), false);

    // Keep the delayed dry path and the effect histories running even in bypass.
    ProcessAudio (audio, processSetup, audioInputs, audioOutputs);
    auto& out = data.outputs[0];
    out.silenceFlags = 0;
    for (int ch = 0; ch < out.numChannels; ++ch)
    {
        const auto silent = [&] (const auto* samples) {
            return std::all_of (samples, samples + data.numSamples, [] (auto x) { return x == 0; });
        };
        if (processSetup.symbolicSampleSize == Steinberg::Vst::kSample32
                ? silent (out.channelBuffers32[ch]) : silent (out.channelBuffers64[ch]))
            out.silenceFlags |= Steinberg::uint64 { 1 } << ch;
    }
    return Steinberg::kResultOk;
}

Steinberg::tresult PLUGIN_API VintageDigital::initialize (Steinberg::FUnknown* host)
{
    const Steinberg::tresult result = Plugin::initialize (host);
    if (result != Steinberg::kResultOk)
        return result;

    updateSlotCells();
    updateParamDetails();
    return result;
}

Steinberg::tresult PLUGIN_API VintageDigital::getState (Steinberg::IBStream* stream)
{
    IByteChunk chunk;
    if (! stream || ! SerializeState (chunk))
        return Steinberg::kResultFalse;

    const Steinberg::int32 bypass = hostBypass.load (std::memory_order_relaxed) ? 1 : 0;
    chunk.Put (&bypass);
    Steinberg::int32 written = 0;
    return stream->write (chunk.GetData(), chunk.Size(), &written) == Steinberg::kResultOk
                   && written == chunk.Size()
               ? Steinberg::kResultOk : Steinberg::kResultFalse;
}

Steinberg::tresult PLUGIN_API VintageDigital::setState (Steinberg::IBStream* stream)
{
    if (! stream)
        return Steinberg::kInvalidArgument;

    // Even a full grid with every wire, sync note and tempo fits in 64 KiB.
    IByteChunk chunk;
    std::array<uint8_t, 4096> buffer;
    for (;;)
    {
        Steinberg::int32 count = 0;
        const auto status = stream->read (buffer.data(), (int) buffer.size(), &count);
        if (count < 0 || count > (int) buffer.size() || chunk.Size() + count > 65536)
            return Steinberg::kResultFalse;
        if (status != Steinberg::kResultOk && status != Steinberg::kResultFalse)
            return Steinberg::kResultFalse;
        if (! count)
            break;
        chunk.PutBytes (buffer.data(), count);
        if (status != Steinberg::kResultOk)
            break;
    }

    const int pos = restoreState (chunk, 0, true);
    if (pos < 0)
        return Steinberg::kResultFalse;

    Steinberg::int32 bypass = 0;
    chunk.Get (&bypass, pos);
    hostBypass.store (bypass != 0, std::memory_order_relaxed);
    if (auto* parameter = parameters.getParameter (kBypassParam))
        parameter->setNormalized (bypass);
    OnRestoreState();
    return Steinberg::kResultOk;
}

bool VintageDigital::SerializeState (IByteChunk& chunk) const
{
    const ChainParams params { const_cast<VintageDigital*> (this), NParams(), getParamValue };
    std::vector<uint8_t> state;
    SyncSettings sync = syncSettings();
    sanitizeSync (graph, sync);
    const TempoSettings tempo = tempoSettings();
    if (! writeState (params, graph, state, &sync, &tempo))
        return false;

    return chunk.PutBytes (state.data(), (int) state.size()) == chunk.Size();
}

int VintageDigital::UnserializeState (const IByteChunk& chunk, int startPos)
{
    return restoreState (chunk, startPos, false);
}

int VintageDigital::restoreState (const IByteChunk& chunk, int startPos, bool requireBypass)
{
    if (startPos < 0 || startPos >= chunk.Size())
        return -1;

    const ChainParams params = chainParams();
    SyncSettings sync;
    TempoSettings tempo;
    ChainGraph restored;
    const int read = readState (params, restored, chunk.GetData() + startPos,
                                chunk.Size() - startPos, &sync, &tempo, requireBypass);
    if (read < 0)
        return -1;

    checkSelection (restored);
    graph = restored;
    updateSlotCells();
    applySyncSettings (sync);
    slotTempos.clear();
    for (int slot = 0; slot < kBlockSlots; ++slot)
        slotTempos.set (slot, tempo.slots[(std::size_t) slot]);

    return startPos + read;
}

Steinberg::tresult PLUGIN_API VintageDigital::getParamValueByString (
    Steinberg::Vst::ParamID tag, Steinberg::Vst::TChar* string,
    Steinberg::Vst::ParamValue& valueNormalized)
{
    if (! string)
        return Steinberg::kResultFalse;

    const int param = (int) tag;
    const int control = stripControlOf (param);
    if (control >= 0 || param == kFixedLatencyParam || param == kManualBpmParam)
    {
        Steinberg::String text (string);
        const double parsed = control >= 0 ? parseStrip (control, text.text8())
                              : param == kFixedLatencyParam ? parseFixedLatency (text.text8())
                                                            : parseField (text.text8(), "BPM");
        if (! std::isfinite (parsed))
            return Steinberg::kResultFalse;
        valueNormalized = GetParam (param)->ToNormalized (parsed);
        return Steinberg::kResultTrue;
    }

    const int slot = blockSlotOf (param);
    const auto* block = blockAtSlot (slot);
    if (! block)
        return Plugin::getParamValueByString (tag, string, valueNormalized);

    const int knob = param - blockKnobParam (slot, 0);
    const EffectInfo& info = getEffectInfo (block->unit, block->effect);
    if (knob < 0 || knob >= info.knobCount)
        return Plugin::getParamValueByString (tag, string, valueNormalized);

    // iPlug2 reads typed values as plain numbers; the knobs need their units, e.g. "2 kHz".
    Steinberg::String text (string);
    const KnobDef& knobDef = info.knobs[knob];
    const int raw = std::clamp (parseKnobValue (knobDef, text.text8(), knobLink (slot, info, knob)),
                                knobDef.min, knobDef.max);
    valueNormalized = knobNormalized (knobDef, raw);
    return Steinberg::kResultTrue;
}
