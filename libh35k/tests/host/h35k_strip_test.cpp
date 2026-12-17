#include "strip_checks.h"

int main ()
{
    testNativeKnobs (kUnitH3500, [] (const EffectInfo&) { return StripCase{ -65.0 }; });
    return failures == 0 ? 0 : 1;
}
