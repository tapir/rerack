#include "sleep_checks.h"

int main()
{
    for (const ConverterMode mode : { ConverterMode::studio, ConverterMode::live })
    {
        rigConverters = mode;
        testEffects ({ { kUnitDP4, "dp4_eq_compressor" }, { kUnitDP4, "dp4_ddl_2u" } });
    }
    return failures == 0 ? 0 : 1;
}
