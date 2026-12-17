#include "strip_checks.h"

int main ()
{
    testNativeKnobs (kUnitR4000,
                     [] (const EffectInfo& info)
                     {
                         if (std::strcmp (info.key, "r4k_ambiator") == 0)
                             return StripCase{ -45.0, true, "position", nullptr, 48000u };
                         return StripCase{ -45.0 };
                     });
    return failures == 0 ? 0 : 1;
}
