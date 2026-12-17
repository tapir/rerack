#include "DryNetwork.h"

#include <algorithm>
#include <cmath>

namespace
{
unsigned ringSize (int reach, int frames)
{
    unsigned size = 1;
    while (size < (unsigned) reach + (unsigned) frames + 2)
        size <<= 1;
    return size;
}
} // namespace

void DryNetwork::Ring::prepare (int reach, int frames)
{
    const unsigned size = ringSize (reach, frames);
    data.assign (size, {});
    mask = size - 1;
    position = start = 0;
}

void DryNetwork::Ring::clear() noexcept
{
    std::fill (data.begin(), data.end(), Pair {});
    position = start = 0;
}

void DryNetwork::Ring::write (const float* left, const float* right, int frames) noexcept
{
    start = position;
    for (int i = 0; i < frames; ++i)
        data[position++ & mask] = { left[i], right[i] };
}

bool DryNetwork::prepare (const std::vector<Timing>& times, int deviceFrames,
                          const std::vector<Wire>& wires, int inputCount, int outputCount,
                          const Resampler& converter, int maxHostFrames, int maxDeviceFrames)
{
    prepared = false;
    if (! converter.convertsRate() || inputCount <= 0 || outputCount <= 0 || times.empty()
        || deviceFrames < 0)
        return false;

    deviceDelay = deviceFrames;
    hostDelay = converter.getLatencySamples();
    devicePerHost = converter.getDevicePerHost();
    inputDelay = converter.getInputDelay();
    phase = 0;
    intoBlock.assign (times.size(), {});
    intoOutput.assign ((std::size_t) outputCount, {});
    for (const Wire& wire : wires)
    {
        const int sources = wire.fromInput ? inputCount : (int) times.size();
        const int dests = wire.toOutput ? outputCount : (int) times.size();
        if (wire.source < 0 || wire.source >= sources || wire.dest < 0 || wire.dest >= dests
            || wire.mask > kWireAll
            || (! wire.fromInput && ! wire.toOutput && wire.source >= wire.dest))
            return false;
        (wire.toOutput ? intoOutput : intoBlock)[(std::size_t) wire.dest].push_back (wire);
    }

    inputs.resize ((std::size_t) inputCount);
    for (Input& input : inputs)
    {
        input.host.prepare (hostDelay, maxHostFrames);
        input.device.prepare (deviceDelay, maxDeviceFrames);
    }
    outputs.resize ((std::size_t) outputCount);
    for (Output& output : outputs)
    {
        output.host.resize ((std::size_t) maxHostFrames);
        output.device.resize ((std::size_t) maxDeviceFrames);
    }
    source.resize (inputs.size());
    passed.resize (times.size());
    tracks.resize (times.size());
    const int reach = std::max (deviceDelay, (int) std::ceil ((hostDelay - inputDelay) * devicePerHost));
    for (std::size_t i = 0; i < times.size(); ++i)
    {
        const Timing timing = times[i];
        if (timing.input < 0 || timing.input > timing.output || timing.output > deviceDelay)
            return false;
        Track& t = tracks[i];
        t.timing = timing;
        const unsigned size = ringSize (reach - timing.input, maxDeviceFrames);
        t.history.assign (size, {});
        t.mask = size - 1;
        t.position = 0;
    }
    prepared = true;
    return true;
}

void DryNetwork::reset() noexcept
{
    for (Input& input : inputs)
    {
        input.host.clear();
        input.device.clear();
    }
    for (Track& t : tracks)
    {
        t.position = 0;
        std::fill (t.history.begin(), t.history.end(), Levels {});
    }
    phase = 0;
}

void DryNetwork::push (int input, const float* hostLeft, const float* hostRight, int hostFrames,
                       const float* deviceLeft, const float* deviceRight, int deviceFrames) noexcept
{
    Input& in = inputs[(std::size_t) input];
    in.host.write (hostLeft, hostRight, hostFrames);
    in.device.write (deviceLeft, deviceRight, deviceFrames);
}

DryNetwork::Pair DryNetwork::gather (const std::vector<Wire>& wires) const noexcept
{
    Pair sum {};
    for (const Wire& wire : wires)
    {
        const Pair& from = (wire.fromInput ? source : passed)[(std::size_t) wire.source];
        if (wire.mask & kWireLL) sum[0] += from[0];
        if (wire.mask & kWireLR) sum[1] += from[0];
        if (wire.mask & kWireRL) sum[0] += from[1];
        if (wire.mask & kWireRR) sum[1] += from[1];
    }
    return sum;
}

void DryNetwork::renderClock (int frames, bool host) noexcept
{
    const int delay = host ? hostDelay : deviceDelay;
    for (int i = 0; i < frames; ++i)
    {
        for (std::size_t j = 0; j < inputs.size(); ++j)
        {
            const Ring& ring = host ? inputs[j].host : inputs[j].device;
            source[j] = ring.data[(ring.start + (unsigned) (i - delay)) & ring.mask];
        }

        // Only the control envelope is interpolated. The audio stays full-band.
        const double at = host ? phase + (i - delay + inputDelay) * devicePerHost : i - delay;
        const int base = (int) std::floor (at);
        const float frac = (float) (at - base);
        for (std::size_t j = 0; j < tracks.size(); ++j)
        {
            Track& t = tracks[j];
            const int in = base + t.timing.input;
            const int out = base + t.timing.output;
            Pair input = t.at (in).input;
            Pair dry = t.at (out).dry;
            if (frac != 0.0f)
                for (std::size_t ch = 0; ch < 2; ++ch)
                {
                    input[ch] += frac * (t.at (in + 1).input[ch] - input[ch]);
                    dry[ch] += frac * (t.at (out + 1).dry[ch] - dry[ch]);
                }
            const Pair sum = gather (intoBlock[j]);
            passed[j] = { sum[0] * input[0] * dry[0], sum[1] * input[1] * dry[1] };
        }
        for (std::size_t j = 0; j < outputs.size(); ++j)
            (host ? outputs[j].host : outputs[j].device)[(std::size_t) i] = gather (intoOutput[j]);
    }
}

void DryNetwork::advanceClock (int hostFrames, int deviceFrames) noexcept
{
    phase += hostFrames * devicePerHost - deviceFrames;
}

void DryNetwork::render (int hostFrames, int deviceFrames) noexcept
{
    renderClock (deviceFrames, false);
    renderClock (hostFrames, true);
    for (Track& t : tracks)
        t.position += (unsigned) deviceFrames;
    advanceClock (hostFrames, deviceFrames);
}

void DryNetwork::removeDevice (int output, float* left, float* right, int frames) const noexcept
{
    const auto& dry = outputs[(std::size_t) output].device;
    for (int i = 0; i < frames; ++i)
    {
        left[i] -= dry[(std::size_t) i][0];
        right[i] -= dry[(std::size_t) i][1];
    }
}

void DryNetwork::addHost (int output, float* left, float* right, int frames) const noexcept
{
    const auto& dry = outputs[(std::size_t) output].host;
    for (int i = 0; i < frames; ++i)
    {
        left[i] += dry[(std::size_t) i][0];
        right[i] += dry[(std::size_t) i][1];
    }
}
