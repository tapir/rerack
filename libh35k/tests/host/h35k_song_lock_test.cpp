#include "song_lock_checks.h"

int main ()
{
    testEngines ({
        { { kUnitH3500, "h35k_phaser" }, -100.0, {} },
        { { kUnitH3500, "h35k_modfactory1" }, -100.0, {} },
        { { kUnitH3500, "h35k_modfactory2" }, -100.0, {} },
        { { kUnitH3500, "h35k_stringmodeller" }, -100.0, {} },
        { { kUnitH3500, "h35k_sweptcombs" }, -100.0, {} },
        { { kUnitH3500, "h35k_patchfactory" }, 0.0, {}, -100.0, false },
        { { kUnitH3500, "h35k_sweptreverb" }, 0.0, {} },
    });

    const Case loops[] = {
        { { kUnitH3500, "h35k_phaser" }, -40.0, {} },
        { { kUnitH3500, "h35k_modfactory1" }, -40.0, {} },
        { { kUnitH3500, "h35k_stringmodeller" }, -40.0, {} },
    };
    for (const Case& entry : loops)
        testLoop (entry);

    return failures == 0 ? 0 : 1;
}
