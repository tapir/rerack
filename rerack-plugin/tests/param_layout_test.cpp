#include "ChainGraph.h"
#include "KnobPages.h"
#include "ParamLayout.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace
{
int failures = 0;

void check (bool condition, const char* label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label);
        ++failures;
    }
}

void testGlobalParams()
{
    check (kDepopParam == 0, "De-pop is the first parameter");
    check (kBpmSourceParam == 1, "BPM Source follows De-pop");
    check (kFirstBlockParam == 2, "the block banks start after the two global parameters");

    check (kGridCells == 40 && kBlockSlots == 36, "the host parameter count is pinned");
    check (kBlockSlots == kGridCells - 4, "the grid has four cells more than it has slot banks");
    const int afterBanks = 2 + kBlockSlots * kBlockKnobs;
    check (totalParameterCount() == afterBanks + 12 * kBlockSlots + 15,
           "the layout holds the banks, strip and global parameters");
    check (kManualBpmParam == afterBanks, "Manual BPM follows the slot banks");
    check (blockKnobParam (0, 0) == 2, "the first knob follows the two global parameters");
    check (stripParam (0, kStripInput) == kManualBpmParam + 1, "the strips follow Manual BPM");
    check (stripParam (kBlockSlots - 1, kStripOutput) == kLimiterParam - 1,
           "the last slot's Output closes the layout before the plugin-wide parameters");
    const int limiter = afterBanks + 1 + 3 * kBlockSlots;
    check (kLimiterParam == limiter, "Limiter is the parameter after the strips");
    check (stripParam (0, kStripTrim) == kLimiterParam + 1 && kFirstTrimParam == limiter + 1,
           "the trims follow Limiter");
    check (stripParam (kBlockSlots - 1, kStripTrim) == kMasterInputParam - 1,
           "the last slot's Trim closes the layout before the master section");
    const int master = limiter + 1 + kBlockSlots;
    check (kMasterInputParam == master && kMasterOutputParam == master + 1 && kMasterMixParam == master + 2,
           "Master Input Gain, Output and Mix follow the trims");
    check (kLatencyModeParam == master + 3 && kFixedLatencyParam == master + 4,
           "Latency and Fixed Latency follow the master section");
    check (parseFixedLatency ("12.5 ms") == 12.5 && parseFixedLatency ("999") == kFixedLatencyMax
               && parseFixedLatency ("-4") == kFixedLatencyMin
               && std::isnan (parseFixedLatency ("x")) && std::isnan (parseFixedLatency ("10 seconds"))
               && formatFixedLatency (20.0) == "20.0 ms",
           "Fixed Latency prints and parses in milliseconds");
    check (stripControlOf (kMasterInputParam) == kStripInput && stripControlOf (kMasterOutputParam) == kStripOutput
               && stripControlOf (kMasterMixParam) == kStripMix,
           "the master parameters take the strip controls' ranges");
    check (kConvertersParam == master + 5, "Converters follows the latency settings");
    check (kSongLockParam == master + 6 && kFirstRightParam == kSongLockParam + 1,
           "right channels follow Song Lock without moving existing automation");
    int right = kFirstRightParam, link = kFirstLinkParam;
    for (int slot = 0; slot <= kBlockSlots; ++slot)
    {
        const int count = slot == kBlockSlots ? kStripBankControls : kStripControls;
        for (int control = 0; control < count; ++control)
        {
            check (stripParam (slot, control, 1) == right && stripControlOf (right) == control,
                   "right channel ID and type match the block and master layout");
            check (stripLinkParam (slot, control) == link, "each control has its own link");
            check (stripParam (slot, control) == stripParam (slot, control, 0)
                       && stripControlOf (stripParam (slot, control)) == control,
                   "the default channel always maps to the left, including the master");
            check (stripControlOf (link) == -1, "links are not numeric strip parameters");
            ++right;
            ++link;
        }
    }
    check (right == kFirstLinkParam && link == totalParameterCount(), "no gaps or overlapping IDs");
    for (const int param : { -1, kDepopParam, kManualBpmParam, kLimiterParam, kLatencyModeParam,
                             kFixedLatencyParam, kConvertersParam, kSongLockParam, totalParameterCount() })
        check (stripControlOf (param) == -1 && blockSlotOf (param) == -1,
               "unrelated IDs do not name a strip or knob");
    check (kStudioConverters == 0 && kLiveConverters == 1, "Converters is Studio, then Live");
    check (stripControlOf (stripParam (4, kStripMix)) == kStripMix
               && stripControlOf (stripParam (4, kStripTrim)) == kStripTrim,
           "a strip parameter names its control");

    bool distinct = true;
    for (int slot = 0; slot < kBlockSlots; ++slot)
        for (int control = 0; control < kStripControls; ++control)
            distinct = distinct && stripParam (slot, control) != kLimiterParam
                       && (control == kStripTrim || stripParam (slot, control) < kLimiterParam);

    check (distinct, "the Input Gain, Mix and Output banks keep their IDs below Limiter");

    check (blockKnobParam (0, 0) == kFirstBlockParam, "the first block knob is the first block parameter");
    check (blockKnobParam (1, 0) == kFirstBlockParam + kBlockKnobs, "each slot owns a whole bank");
    check (blockKnobParam (kBlockSlots - 1, kBlockKnobs - 1) == kManualBpmParam - 1,
           "the last slot's last knob is the parameter before Manual BPM");

    bool inside = true;
    for (int slot = 0; slot < kBlockSlots; ++slot)
        for (int knob = 0; knob < kBlockKnobs; ++knob)
        {
            const int param = blockKnobParam (slot, knob);
            inside = inside && param >= kFirstBlockParam && param < kManualBpmParam
                     && blockSlotOf (param) == slot && stripControlOf (param) == -1;
        }

    check (inside, "every block knob parameter is inside the layout");
}

void testKnobMapping()
{
    bool mapped = true;
    bool monotone = true;
    bool rounded = true;
    int widest = 0;

    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const EffectInfo& info = getEffectInfo (unit, effect);
            check (validEffect (unit, effect) && findUnit (getUnitName (unit)) == unit
                       && findEffect (unit, info.key) == effect, "catalog names round trip");
            widest = info.knobCount > widest ? info.knobCount : widest;
            check (info.knobCount <= kBlockKnobs, info.key);
            check (info.knobCount > 0, info.key);
            chainui::KnobPages layout;
            layout.build (info);
            std::array<bool, kMaxKnobs> visible {};
            for (int index = 0; index < layout.count; ++index)
            {
                const auto& page = layout.pages[(std::size_t) index];
                check (page.name && page.name[0] && page.count > 0, info.key);
                check (page.knobAt (-1) == -1 && page.knobAt (page.count) == -1, info.key);
                for (int i = 0; i < page.count; ++i)
                    visible[(std::size_t) page.knobAt (i)] = true;
            }

            for (int knob = 0; knob < info.knobCount; ++knob)
            {
                const KnobDef& def = info.knobs[knob];
                check (visible[(std::size_t) knob] == (! def.fixed && knob != info.bpmKnob), info.key);
                check (def.max > def.min, info.key);

                for (const int raw : { def.min, def.def, def.max, def.min + 1, def.max - 1 })
                {
                    if (raw < def.min || raw > def.max)
                        continue;

                    const double normalized = knobNormalized (def, raw);
                    mapped = mapped && normalized >= 0.0 && normalized <= 1.0;
                    rounded = rounded && knobRaw (def, normalized) == raw;
                }

                for (int raw = def.min; raw < def.max; ++raw)
                    monotone = monotone && knobNormalized (def, raw) < knobNormalized (def, raw + 1);
            }
        }

    check (findUnit ("") == -1 && findEffect (0, "") == -1
               && findEffect (-1, getEffectInfo (0, 0).key) == -1
               && findEffect (kUnitCount, getEffectInfo (kUnitCount - 1, 0).key) == -1,
           "unknown names and invalid units cannot resolve to a different effect");
    check (mapped, "every knob value normalizes into 0..1");
    check (rounded, "the mapping round trips through its rounding");
    check (monotone, "the mapping is strictly increasing");
    check (widest == kBlockKnobs, "block banks match the widest effect");
}

void testKnobFields()
{
    // A preset file names a block's knobs by field, so one effect cannot use a field twice.
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const EffectInfo& info = getEffectInfo (unit, effect);
            bool unique = true;

            for (int knob = 0; knob < info.knobCount; ++knob)
                for (int other = 0; other < knob; ++other)
                    unique = unique && std::strcmp (info.knobs[knob].field, info.knobs[other].field) != 0;

            check (unique, info.key);
        }
}

void testCellNames()
{
    check (cellName (cellIndex (0, 0)) == "A1", "the grid starts at A1");
    check (cellName (kInputCell) == "B1", "In is B1");
    check (cellName (kOutputCell) == "B10", "Out is B10");
    check (cellName (cellIndex (2, 0)) == "C1" && cellName (cellIndex (2, kGridCols - 1)) == "C10",
           "the middle rows are named like every other");
    check (cellName (cellIndex (kGridRows - 1, kGridCols - 1)) == "D10", "the grid ends at D10");

    bool roundTrip = true;
    for (int cell = 0; cell < kGridCells; ++cell)
        roundTrip = roundTrip && cellFromName (cellName (cell)) == cell;

    check (roundTrip, "every cell name names its cell back");
    check (cellFromName ("A1") == cellIndex (0, 0) && cellFromName ("D10") == cellIndex (3, 9),
           "a name maps to its cell");
    check (cellFromName ("") < 0 && cellFromName ("E1") < 0 && cellFromName ("A0") < 0
               && cellFromName ("A11") < 0 && cellFromName ("B2x") < 0 && cellFromName ("12") < 0,
           "a name outside the grid maps to nothing");
}
void testManualBpm()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();

    check (blockBpm (true, 60.0, 120.0) == 60.0, "the manual BPM wins when BPM Source says Manual");
    check (blockBpm (false, 60.0, 120.0) == 120.0, "the host BPM wins when BPM Source says DAW");
    check (blockBpm (true, 90.0, nan) == 90.0, "a host that gives no tempo leaves the manual one");
    check (blockBpm (false, 90.0, nan) == 90.0 && blockBpm (false, 90.0, 0.0) == 90.0
               && blockBpm (false, 90.0, -120.0) == 90.0
               && blockBpm (false, 90.0, std::numeric_limits<double>::infinity()) == 90.0,
           "and one the tempo cannot be read from leaves it too");
    check (blockBpm (false, 90.0, 97.25) == 97.25, "the host's tempo is followed unrounded");

    check (std::abs (beatMsOf (blockBpm (true, 20.0, 120.0)) - 3000.0) < 1.0e-9,
           "20 BPM is three seconds per beat");
    check (std::abs (beatMsOf (blockBpm (true, 60.0, 120.0)) - 1000.0) < 1.0e-9,
           "60 BPM is one second per beat, the preset tap tempo");
    check (std::abs (beatMsOf (120.0) - 500.0) < 1.0e-9, "120 BPM is half a second per beat");
    check (std::abs (beatMsOf (300.0) - 200.0) < 1.0e-9, "300 BPM is a fifth of a second per beat");

    check (std::isnan (beatMsOf (0.0)) && std::isnan (beatMsOf (-120.0)) && std::isnan (beatMsOf (nan))
               && std::isnan (beatMsOf (std::numeric_limits<double>::infinity())),
           "a BPM nothing can divide by gives a beat length of NaN");
}
} // namespace

int main()
{
    std::printf ("Global parameters\n");
    testGlobalParams();

    std::printf ("Knob mapping\n");
    testKnobMapping();

    std::printf ("Knob fields\n");
    testKnobFields();

    std::printf ("Cell names\n");
    testCellNames();

    std::printf ("Manual BPM\n");
    testManualBpm();

    std::printf ("%s\n", failures == 0 ? "param_layout_test: PASS" : "param_layout_test: FAIL");
    return failures == 0 ? 0 : 1;
}
