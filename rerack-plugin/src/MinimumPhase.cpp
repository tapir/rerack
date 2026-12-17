#include "MinimumPhase.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <utility>

namespace
{
constexpr double kPi = 3.14159265358979323846;

using Spectrum = std::vector<std::complex<double>>;

// In place, size a power of two; the inverse is not scaled.
void transform (Spectrum& data, bool inverse)
{
    const std::size_t size = data.size();

    for (std::size_t i = 1, j = 0; i < size; ++i)
    {
        std::size_t bit = size >> 1;
        for (; (j & bit) != 0; bit >>= 1)
            j ^= bit;

        j ^= bit;
        if (i < j)
            std::swap (data[i], data[j]);
    }

    Spectrum twiddle (size / 2);
    for (std::size_t k = 0; k < twiddle.size(); ++k)
        twiddle[k] = std::polar (1.0, (inverse ? 2.0 : -2.0) * kPi * (double) k / (double) size);

    for (std::size_t length = 2; length <= size; length <<= 1)
    {
        const std::size_t stride = size / length;

        for (std::size_t start = 0; start < size; start += length)
            for (std::size_t k = 0; k < length / 2; ++k)
            {
                const std::complex<double> odd = data[start + k + length / 2] * twiddle[k * stride];
                data[start + k + length / 2] = data[start + k] - odd;
                data[start + k] += odd;
            }
    }
}
} // namespace

std::vector<double> magnitudeSpectrum (const std::vector<double>& samples, std::size_t size)
{
    Spectrum data (size);
    for (std::size_t i = 0; i < samples.size() && i < size; ++i)
        data[i] = samples[i];

    transform (data, false);

    std::vector<double> bins (size / 2 + 1);
    for (std::size_t k = 0; k < bins.size(); ++k)
        bins[k] = std::abs (data[k]);

    return bins;
}

std::vector<double> minimumPhaseImpulse (const std::vector<double>& bins, double floorDb)
{
    const std::size_t size = (bins.size() - 1) * 2;
    const double floor = std::pow (10.0, floorDb / 20.0);

    Spectrum data (size);
    for (std::size_t k = 0; k < bins.size(); ++k)
        data[k] = std::log (std::max (bins[k], floor));

    for (std::size_t k = 1; k < size / 2; ++k)
        data[size - k] = data[k];

    transform (data, true);

    // The real cepstrum, folded: the minimum phase response keeps the positive time half, twice.
    Spectrum folded (size);
    folded[0] = data[0].real() / (double) size;
    for (std::size_t n = 1; n < size / 2; ++n)
        folded[n] = 2.0 * data[n].real() / (double) size;

    folded[size / 2] = data[size / 2].real() / (double) size;
    transform (folded, false);

    for (std::complex<double>& value : folded)
        value = std::exp (value);

    transform (folded, true);

    std::vector<double> impulse (size);
    for (std::size_t n = 0; n < size; ++n)
        impulse[n] = folded[n].real() / (double) size;

    return impulse;
}
