#pragma once

#include <cstddef>
#include <vector>

// The magnitude of the spectrum of `samples`, zero padded to `size` (a power of two), on the
// size / 2 + 1 bins from DC to Nyquist.
std::vector<double> magnitudeSpectrum (const std::vector<double>& samples, std::size_t size);

// The causal impulse response, 2 * (bins.size() - 1) samples long, whose spectrum has the magnitude
// `bins` gives from DC to Nyquist: the real cepstrum folded onto positive time. A bin under
// `floorDb` is raised to it, so the zeros of a stopband do not send the logarithm to minus
// infinity. The bin count is a power of two plus one.
std::vector<double> minimumPhaseImpulse (const std::vector<double>& bins, double floorDb);
