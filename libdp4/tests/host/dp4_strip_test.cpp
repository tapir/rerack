#include "strip_checks.h"

int main ()
{
    testNativeKnobs (kUnitDP4, [] (const EffectInfo&) { return StripCase{ -60.0 }; });
    return failures == 0 ? 0 : 1;
}
