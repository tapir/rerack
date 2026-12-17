#pragma once

#include "EffectCatalog.h"

#include <limits>

// What one tempo-driven knob really runs at: the time in ms or the rate in Hz the library reports
// for the knob's note, and whether the effect's limit held it there.
struct TempoReport
{
    double value = std::numeric_limits<double>::quiet_NaN(); // ms or Hz, NaN while no tempo drives it
    bool limited = false;
    bool shown = false; // the knob is one the report covers
    bool rate = false;  // `value` is a rate in Hz, else a time in ms
};

// The report for one knob of an effect, from the raw knob values the engine gets and the beat length
// it runs at. Pure, so the UI thread builds it as the engine would.
TempoReport tempoReportOf (int unit, int effect, const EngineContext& context, const int* values,
                           double beatMs, int knob);
