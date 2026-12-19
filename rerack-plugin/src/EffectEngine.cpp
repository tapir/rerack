#include "EffectEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace
{
class Engine final : public IEngine
{
public:
    Engine (const rr_device& device, int index)
        : unit (device), effect (index), info (unit.effects[effect]), api (*info.engine),
          instance (std::calloc (1, api.bytes), std::free)
    {
    }

    void prepare (const EngineContext& context, const int* values, double beatMs) override
    {
        if (rate != context.sample_rate)
            valid = false;
        rate = context.sample_rate;
        configure (values, beatMs);
        reset();
    }

    void reset() noexcept override
    {
        if (valid)
            api.reset (instance.get());
    }

    void update (const int* values, double beatMs) override
    {
        if (! hasUpdate (values, beatMs))
            return;
        const bool initializing = ! valid;
        configure (values, beatMs);
        if (initializing && valid)
            api.reset (instance.get());
    }

    bool hasUpdate (const int* values, double beatMs) const override
    {
        return ! valid || ! std::equal (values, values + info.knobCount, snapshot.begin())
               || (api.takesBeat && ! (std::isnan (beatMs) && std::isnan (lastBeat))
                   && std::memcmp (&beatMs, &lastBeat, sizeof (beatMs)) != 0);
    }

    void snapshotTo (IEngine& shadow) const override
    {
        auto& copy = static_cast<Engine&> (shadow);
        api.copy (copy.instance.get(), instance.get());
        copy.valid = valid;
        copy.rate = rate;
        copy.channels = channels;
        copy.snapshot = snapshot;
        copy.lastBeat = lastBeat;
    }

    void process (const float* inL, const float* inR, float* outL, float* outR, int frames,
                  rr_input_mode wetMode) override
    {
        if (! valid || frames <= 0)
            return;

        const auto mode = effectiveWetMode (*channels, wetMode);
        if (mode == RR_MODE_STEREO || mode == RR_MODE_SWAP)
        {
            if (mode == RR_MODE_SWAP)
                std::swap (inL, inR);
            api.process (instance.get(), inL, inR, outL, outR, static_cast<std::size_t> (frames));
            return;
        }

        // A connector unused by the wet effect can still feed the device's direct mixer.
        const auto render = [&] (const float* mono, int offset, int count) {
            api.process (instance.get(), channels->left == RR_CH_UNUSED ? inL + offset : mono,
                         channels->right == RR_CH_UNUSED ? inR + offset : mono,
                         outL + offset, outR + offset, static_cast<std::size_t> (count));
        };
        if (mode != RR_MODE_AVERAGE)
        {
            render (mode == RR_MODE_RIGHT ? inR : inL, 0, frames);
            return;
        }

        float mono[256];
        for (int offset = 0; offset < frames; offset += 256)
        {
            const int count = std::min (frames - offset, 256);
            for (int i = 0; i < count; ++i)
                mono[i] = 0.5f * (inL[offset + i] + inR[offset + i]);
            render (mono, offset, count);
        }
    }

    void align (double position) override
    {
        if (valid && api.align)
            api.align (instance.get(), position);
    }

    bool isValid() const override { return valid; }
    bool allocated() const { return instance != nullptr; }

private:
    void configure (const int* values, double beatMs)
    {
        // A rejected change leaves the previous configuration playing at the same rate.
        if (! api.configure (instance.get(), &info, rate, values, beatMs))
            return;

        channels = unit.channels (effect, values, rate);
        valid = channels != nullptr;
        std::copy_n (values, info.knobCount, snapshot.begin());
        lastBeat = beatMs;
    }

    const rr_device& unit;
    int effect;
    const rr_channels* channels = nullptr;
    const EffectInfo& info;
    const rr_engine& api;
    std::unique_ptr<void, decltype (&std::free)> instance;
    std::array<int, kMaxKnobs> snapshot {};
    double lastBeat = 0.0;
    unsigned rate = 0;
    bool valid = false;
};
} // namespace

std::unique_ptr<IEngine> createEffectEngine (int unit, int index)
{
    if (! validEffect (unit, index))
        return {};
    const auto& info = getEffectInfo (unit, index);
    if (! info.engine || info.knobCount < 0 || info.knobCount > kMaxKnobs)
        return {};
    auto engine = std::make_unique<Engine> (getDevice (unit), deviceEffectIndex (unit, index));
    if (! engine->allocated())
        return {};
    return engine;
}
