#include "strip_checks.h"

int main ()
{
    int chorus = -1;
    for (int effect = 0; effect < getEffectCount (kUnitGMajor2); ++effect)
        if (std::strcmp (getEffectInfo (kUnitGMajor2, effect).key, "cchorus") == 0)
            chorus = effect;

    const auto strip = defaultStereoStrip (kUnitGMajor2, chorus).channels[0];
    check (std::abs (strip.mix - 50.0) < 1.0e-9 && std::abs (strip.outputDb) < 1.0e-9 && strip.inputDb == 0.0,
           "a new chorus starts at the device's own 50 % mix");

    testNativeKnobs (kUnitGMajor2, [] (const EffectInfo&) { return StripCase{ -90.0 }; });
    return failures == 0 ? 0 : 1;
}
