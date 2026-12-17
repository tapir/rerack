#include "strip_checks.h"

int main ()
{
    testNativeKnobs (kUnitIntellifex,
                     [] (const EffectInfo&) { return StripCase{ -45.0, true, nullptr, "direct_hush" }; });
    return failures == 0 ? 0 : 1;
}
