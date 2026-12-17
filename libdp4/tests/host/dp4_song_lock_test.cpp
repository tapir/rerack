#include "song_lock_checks.h"

int main ()
{
    testEngines ({
        { { kUnitDP4, "dp4_hall_reverb" }, 0.0, {} },
        { { kUnitDP4, "dp4_large_room_rev" }, 0.0, {}, -60.0 },
        { { kUnitDP4, "dp4_small_room_rev" }, 0.0, {}, -60.0 },
        { { kUnitDP4, "dp4_voice_chorus8" }, 0.0, {} },
        { { kUnitDP4, "dp4_eq_chorus_ddl" }, 0.0, {} },
        { { kUnitDP4, "dp4_flanger" }, 0.0, {} },
        { { kUnitDP4, "dp4_phaser_ddl" }, 0.0, {} },
        { { kUnitDP4, "dp4_pitchshift_ddl" }, 0.0, {} },
        { { kUnitDP4, "dp4_eq_tremolo_ddl" }, 0.0, {} },
        { { kUnitDP4, "dp4_eq_vibrato_ddl" }, 0.0, {} },
        { { kUnitDP4, "dp4_eq_panner_ddl" }, 0.0, {} },
        { { kUnitDP4, "dp4_eq_flanger_ddl" }, 0.0, {} },
        { { kUnitDP4, "dp4_eq_ddl_with_lfo" }, 0.0, {} },
        { { kUnitDP4, "dp4_rotating_speaker" }, 0.0, {} },
    });

    const Case loops[] = {
        { { kUnitDP4, "dp4_hall_reverb" }, 0.0, {} },     { { kUnitDP4, "dp4_voice_chorus8" }, 0.0, {} },
        { { kUnitDP4, "dp4_eq_chorus_ddl" }, 0.0, {} },   { { kUnitDP4, "dp4_flanger" }, 0.0, {} },
        { { kUnitDP4, "dp4_phaser_ddl" }, 0.0, {} },      { { kUnitDP4, "dp4_pitchshift_ddl" }, 0.0, {} },
        { { kUnitDP4, "dp4_eq_tremolo_ddl" }, 0.0, {} },  { { kUnitDP4, "dp4_eq_vibrato_ddl" }, 0.0, {} },
        { { kUnitDP4, "dp4_eq_panner_ddl" }, 0.0, {} },   { { kUnitDP4, "dp4_eq_flanger_ddl" }, 0.0, {} },
        { { kUnitDP4, "dp4_eq_ddl_with_lfo" }, 0.0, {} }, { { kUnitDP4, "dp4_rotating_speaker" }, 0.0, {} },
    };
    for (const Case& entry : loops)
        testLoop (entry);

    return failures == 0 ? 0 : 1;
}
