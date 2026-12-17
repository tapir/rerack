#include "song_lock_checks.h"

int main ()
{
    testEngines ({
        { { kUnitR4000, "r4k_reverb4" }, -100.0, {} },
        { { kUnitR4000, "r4k_vss3" },
          -100.0,
          { { "mod_type", 2 },
            { "mod_width", 100 },
            { "space_mod_type", 1 },
            { "space_mod_depth", 30 },
            { "space_mod_width", 50 },
            { "early_level", -20 },
            { "reverb_level", -10 } } },
        { { kUnitR4000, "r4k_vss4" }, -25.0, {}, -30.0 },
    });

    const Case loops[] = {
        { { kUnitR4000, "r4k_reverb4" }, -40.0, {} },
        { { kUnitR4000, "r4k_vss4" }, -40.0, {} },
    };
    for (const Case& entry : loops)
        testLoop (entry);

    return failures == 0 ? 0 : 1;
}
