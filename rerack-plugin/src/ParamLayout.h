#pragma once

#include "BlockStrip.h"
#include "ChainGraph.h"
#include "EffectCatalog.h"
#include "NumberText.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

inline constexpr int kDepopParam = 0;
inline constexpr int kBpmSourceParam = kDepopParam + 1;
inline constexpr int kFirstBlockParam = kBpmSourceParam + 1;

// The choices of BPM Source.
inline constexpr int kManualBpm = 0;
inline constexpr int kDawBpm = 1;

// Every block slot owns a bank of knobs, one per knob the catalogs can have. The bank a slot
// gets does not depend on its effect, so placing one keeps the host's automation IDs.
inline constexpr int blockKnobParam (int slot, int knob)
{
    return kFirstBlockParam + slot * kBlockKnobs + knob;
}

// Manual BPM follows every slot bank.
inline constexpr int kManualBpmParam = kFirstBlockParam + kBlockSlots * kBlockKnobs;

inline constexpr int blockSlotOf (int param)
{
    return param >= kFirstBlockParam && param < kManualBpmParam
               ? (param - kFirstBlockParam) / kBlockKnobs : -1;
}

// Each slot's strip, Input, Mix and Output, follows Manual BPM.
inline constexpr int kStripBankControls = 3;
inline constexpr int kFirstStripParam = kManualBpmParam + 1;

// Plugin-wide parameters follow the strips.
inline constexpr int kLimiterParam = kFirstStripParam + kBlockSlots * kStripBankControls;

// Each slot's Trim, appended after Limiter; the strip's fourth control.
inline constexpr int kFirstTrimParam = kLimiterParam + 1;

// The master section, appended after the trims: Input and Output in dB, Mix in percent, on the
// ranges and text of the strip controls of the same name.
inline constexpr int kMasterInputParam = kFirstTrimParam + kBlockSlots;
inline constexpr int kMasterOutputParam = kMasterInputParam + 1;
inline constexpr int kMasterMixParam = kMasterOutputParam + 1;

// Latency is Follow graph or Fixed; Fixed Latency, in milliseconds, is what Fixed reports.
inline constexpr int kLatencyModeParam = kMasterMixParam + 1;
inline constexpr int kFixedLatencyParam = kLatencyModeParam + 1;
inline constexpr int kLatencyFollow = 0;
inline constexpr int kLatencyFixed = 1;
// A few cross-rate hops at 44.1 or 48 kHz cost about 4 to 8 ms each, so 20 ms holds a typical
// rack; 250 ms covers a long chain of them at the cost of a host that waits that long.
inline constexpr double kFixedLatencyMin = 0.0;
inline constexpr double kFixedLatencyMax = 250.0;
inline constexpr double kFixedLatencyDefault = 20.0;

// The converters of every rate domain, appended after Fixed Latency.
inline constexpr int kConvertersParam = kFixedLatencyParam + 1;

// The choices of Converters.
inline constexpr int kStudioConverters = 0;
inline constexpr int kLiveConverters = 1;

// Song Lock, On or Off, appended after Converters.
inline constexpr int kSongLockParam = kConvertersParam + 1;

// Slot kBlockSlots is the three-control master. Link flags affect gestures, never automation.
inline constexpr int kFirstRightParam = kSongLockParam + 1;
inline constexpr int kFirstLinkParam = kFirstRightParam + kBlockSlots * kStripControls + kStripBankControls;

inline constexpr int stripControlCount (int slot)
{
    return slot == kBlockSlots ? kStripBankControls : kStripControls;
}

inline constexpr int stripLinkParam (int slot, int control)
{
    return kFirstLinkParam + slot * kStripControls + control;
}

inline constexpr int stripParam (int slot, int control, int channel = 0)
{
    if (channel == 1)
        return kFirstRightParam + slot * kStripControls + control;
    if (slot != kBlockSlots)
        return control == kStripTrim ? kFirstTrimParam + slot
                                     : kFirstStripParam + slot * kStripBankControls + control;
    return control == kStripInput ? kMasterInputParam
           : control == kStripMix ? kMasterMixParam : kMasterOutputParam;
}

// Link switches and non-strip parameters have no numeric strip control.
inline constexpr int stripControlOf (int param)
{
    if (param >= kFirstStripParam && param < kLimiterParam)
        return (param - kFirstStripParam) % kStripBankControls;
    if (param >= kFirstTrimParam && param < kMasterInputParam)
        return kStripTrim;
    if (param >= kFirstRightParam && param < kFirstLinkParam)
        return (param - kFirstRightParam) % kStripControls;
    switch (param)
    {
        case kMasterInputParam: return kStripInput;
        case kMasterOutputParam: return kStripOutput;
        case kMasterMixParam: return kStripMix;
        default: return -1;
    }
}

inline constexpr int totalParameterCount()
{
    return stripLinkParam (kBlockSlots, kStripOutput) + 1;
}

static_assert (kMaxKnobs == kBlockKnobs, "an effect's knobs are those of a block's parameter bank");

// A latency in milliseconds as the editor and the host show it, and the value a typed text names.
inline std::string formatFixedLatency (double milliseconds)
{
    char text[32];
    formatNumber (text, sizeof (text), "%.1f ms", milliseconds);
    return text;
}

inline double parseFixedLatency (const char* text)
{
    return std::clamp (parseField (text, "ms"), kFixedLatencyMin, kFixedLatencyMax);
}

// "B3": the grid coordinate a block's parameters are named after.
inline std::string cellName (int cell)
{
    return std::string (1, (char) ('A' + cellRow (cell))) + std::to_string (cellCol (cell) + 1);
}

// The cell a name like "B10" gives, or -1.
inline int cellFromName (const std::string& name)
{
    if (name.size() < 2 || name.size() > 3 || name[0] < 'A' || name[0] >= 'A' + kGridRows)
        return -1;

    int col = 0;
    for (std::size_t i = 1; i < name.size(); ++i)
    {
        if (name[i] < '0' || name[i] > '9')
            return -1;

        col = col * 10 + (name[i] - '0');
    }

    return col >= 1 && col <= kGridCols ? cellIndex (name[0] - 'A', col - 1) : -1;
}

// The tempo the blocks follow: the manual one when BPM Source says Manual, else the host's while
// it gives a usable one. Never NaN, so a block always has a beat.
inline double blockBpm (bool manual, double manualBpm, double hostBpm)
{
    const bool hostUsable = std::isfinite (hostBpm) && hostBpm > 0.0;
    return ! manual && hostUsable ? hostBpm : manualBpm;
}

// The beat length a tempo synced knob or a library's beat field takes, or NaN when the BPM is not
// a usable number.
inline double beatMsOf (double bpm)
{
    return std::isfinite (bpm) && bpm > 0.0 ? 60000.0 / bpm
                                           : std::numeric_limits<double>::quiet_NaN();
}

// The block parameters are plain 0..1 values; the knob's own range stays in the catalog.
inline double knobNormalized (const KnobDef& knob, int raw)
{
    return (double) (raw - knob.min) / (double) (knob.max - knob.min);
}

inline int knobRaw (const KnobDef& knob, double normalized)
{
    return knob.min + (int) std::lround (normalized * (double) (knob.max - knob.min));
}

// The raw value a block's engine runs with for one of its knob parameters.
inline int engineKnobRaw (const KnobDef& knob, double normalized)
{
    return engineRaw (knob, knobRaw (knob, normalized));
}
