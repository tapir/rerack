#pragma once

#include <cmath>
#include <limits>

// The beats tempo-synced LFOs count while the blocks keep the manual tempo, which the host's
// own beat count knows nothing of: the project time at that tempo, from the song start. A tempo
// change carries the count on from where it stood, so an LFO keeps its phase. A start or a jump of
// the project time counts from the song start again, so a loop sounds the same on every pass.
class ManualBeats
{
public:
    void reset() noexcept { expected = std::numeric_limits<double>::quiet_NaN(); }

    // The count at `seconds` of project time, the first frame of a call of `frames` host frames.
    // NaN, and a fresh start, for a time or a tempo that is not a usable number.
    double at (double seconds, double bpm, int frames, double hostRate) noexcept
    {
        if (! std::isfinite (seconds) || ! std::isfinite (bpm) || bpm <= 0.0 || hostRate <= 0.0)
        {
            reset();
            return std::numeric_limits<double>::quiet_NaN();
        }

        // The gap ChainPlan::alignToSong takes for a jump of the project time.
        if (! (std::abs (seconds - expected) <= 0.005))
        {
            originSeconds = 0.0;
            originBeats = 0.0;
        }
        else if (bpm != tempo)
        {
            originBeats += (seconds - originSeconds) * tempo / 60.0;
            originSeconds = seconds;
        }

        tempo = bpm;
        expected = seconds + frames / hostRate;
        return originBeats + (seconds - originSeconds) * bpm / 60.0;
    }

private:
    double expected = std::numeric_limits<double>::quiet_NaN();
    double originSeconds = 0.0;
    double originBeats = 0.0;
    double tempo = 0.0;
};
