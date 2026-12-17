#include "sleep_checks.h"

namespace
{
void testNeverRests()
{
    const Kind generator{ kUnitDP4, "dp4_sine_noise_gen" };
    constexpr double kHostRate = 44100.0;
    Rig rig;
    check (rig.prepare (single (generator), kHostRate, kBlock), "the plan prepares");
    rig.setStrips (100.0);
    const int effect = findEffect (generator.unit, generator.key);
    const double deviceRate = getUnitDeviceRate (generator.unit, kHostRate);
    const int window = getEffectInfo (generator.unit, effect).engine->sleepFrames (deviceRate);
    feed (rig, (int) std::ceil (((double) window / deviceRate + 1.0) * kHostRate));
    check (! only (rig).sleeping(), "the generator stays awake past its idle window in silence");
}
} // namespace

int main()
{
    for (const ConverterMode mode : { ConverterMode::studio, ConverterMode::live })
    {
        rigConverters = mode;
        testNeverRests();
        testEffects ({ { kUnitDP4, "dp4_eq_compressor" }, { kUnitDP4, "dp4_ddl_2u" } });
    }
    return failures == 0 ? 0 : 1;
}
