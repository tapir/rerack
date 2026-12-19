#include "TempoReport.h"

TempoReport tempoReportOf (int unit, int effect, const EngineContext& context, const int* values,
                           double beatMs, int knob)
{
    const auto& device = getDevice (unit);
    rr_tempo result {};
    if (! device.tempo || ! device.tempo (deviceEffectIndex (unit, effect), knob, values,
                                         context.sample_rate, beatMs, &result))
        return {};

    return { result.value, result.limited != 0, true, result.rate != 0 };
}
