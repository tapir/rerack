#include "sleep_checks.h"

int main()
{
    for (const ConverterMode mode : { ConverterMode::studio, ConverterMode::live })
    {
        rigConverters = mode;
        testEffects ({ { kUnitIntellifex, "ifx_delay" } });
    }
    return failures == 0 ? 0 : 1;
}
