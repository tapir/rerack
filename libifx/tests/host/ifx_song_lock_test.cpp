#include "song_lock_checks.h"

int main ()
{
    testEngines ({
        { { kUnitIntellifex, "ifx_chorus8" }, -55.0, {} },
        { { kUnitIntellifex, "ifx_chorus_reverb" }, -55.0, {} },
        { { kUnitIntellifex, "ifx_pitch" }, -100.0, {} },
        { { kUnitIntellifex, "ifx_pitch_reverb" }, -100.0, {} },
    });

    const Case loops[] = {
        { { kUnitIntellifex, "ifx_chorus8" }, -40.0, {} },
        { { kUnitIntellifex, "ifx_pitch" }, -40.0, {} },
    };
    for (const Case& entry : loops)
        testLoop (entry);

    return failures == 0 ? 0 : 1;
}
