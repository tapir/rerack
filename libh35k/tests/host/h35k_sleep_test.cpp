#include "sleep_checks.h"

int main()
{
    for (const ConverterMode mode : { ConverterMode::studio, ConverterMode::live })
    {
        rigConverters = mode;
        testEffects ({ { kUnitH3500, "h35k_diatonicshift" } });
    }
    return failures == 0 ? 0 : 1;
}
