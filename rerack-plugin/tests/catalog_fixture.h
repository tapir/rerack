#pragma once

#include "chain_plan_fixtures.h"
#include "ChainPlan.h"

#include <string>
#include <vector>

namespace fixture_cases
{
struct Conversion
{
    std::string label;
    double host;
    double device;
    int latency;
};

inline Conversion conversion (chain_fixtures::Fixture ref, double host)
{
    return { std::string (ref.key()) + " at " + std::to_string ((int) host) + " Hz",
             host, getUnitDeviceRate (ref.unit, host), getUnitDeviceLatency (ref.unit, ref.effect, host) };
}

inline const std::vector<Conversion>& conversions()
{
    using namespace chain_fixtures;
    static const std::vector<Conversion> cases {
        conversion (shifter(), 48000.0), conversion (reverb(), 48000.0),
        conversion (hall(), 44100.0),    conversion (reverb(), 96000.0),
        conversion (chorus(), 96000.0),  conversion (shifter(), 88200.0),
        conversion (chorus(), 192000.0), conversion (room(), 176400.0),
        conversion (shifter(), 16000.0), conversion (hall(), 48000.0)
    };
    return cases;
}
} // namespace fixture_cases
