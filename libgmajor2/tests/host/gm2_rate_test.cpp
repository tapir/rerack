#include "EffectCatalog.h"

#include <cstdio>

namespace
{
int failures = 0;

void check (bool condition, const char* label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label);
        ++failures;
    }
}

void testDeviceRate()
{
    struct Case
    {
        double hostRate;
        unsigned deviceRate;
    };

    const Case cases[] = {
        { 44100.0, 44100 },  { 48000.0, 48000 },  { 88200.0, 44100 }, { 96000.0, 48000 },
        { 176400.0, 44100 }, { 192000.0, 48000 }, { 16000.0, 48000 }, { 32000.0, 48000 },
        { 8000.0, 48000 },   { 22050.0, 44100 },  { 11025.0, 44100 }, { 64000.0, 48000 },
    };

    char label[96];
    for (const Case& testCase : cases)
    {
        std::snprintf (label, sizeof (label), "%g Hz host runs the effects at %u Hz",
                       testCase.hostRate, testCase.deviceRate);
        check (getDevice (kUnitGMajor2).deviceRate (testCase.hostRate) == testCase.deviceRate, label);
    }
}
} // namespace

int main()
{
    testDeviceRate();

    std::printf ("%s\n", failures == 0 ? "gm2_rate_test: PASS" : "gm2_rate_test: FAIL");
    return failures == 0 ? 0 : 1;
}
