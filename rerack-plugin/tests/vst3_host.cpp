#include "ParamLayout.h"

#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/utility/memoryibstream.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <type_traits>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace
{
int failures = 0;

void check (bool ok, const char* message)
{
    if (! ok)
    {
        std::fprintf (stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

void require (bool ok, const char* message)
{
    check (ok, message);
    if (! ok)
        std::exit (1);
}

struct Host final : HostApplication, Linux::IRunLoop
{
    Linux::ITimerHandler* timer = nullptr;

    uint32 PLUGIN_API addRef() override { return HostApplication::addRef(); }
    uint32 PLUGIN_API release() override { return HostApplication::release(); }
    tresult PLUGIN_API queryInterface (const TUID id, void** object) override
    {
        QUERY_INTERFACE (id, object, Linux::IRunLoop::iid, Linux::IRunLoop)
        return HostApplication::queryInterface (id, object);
    }
    tresult PLUGIN_API registerEventHandler (Linux::IEventHandler*, Linux::FileDescriptor) override
    {
        return kNotImplemented;
    }
    tresult PLUGIN_API unregisterEventHandler (Linux::IEventHandler*) override { return kNotImplemented; }
    tresult PLUGIN_API registerTimer (Linux::ITimerHandler* handler, Linux::TimerInterval) override
    {
        timer = handler;
        return kResultOk;
    }
    tresult PLUGIN_API unregisterTimer (Linux::ITimerHandler* handler) override
    {
        if (handler != timer)
            return kInvalidArgument;
        timer = nullptr;
        return kResultOk;
    }
};

template <typename Sample>
void exercise (const VST3::Hosting::PluginFactory& factory, const VST3::UID& id)
{
    Host host;
    auto plugin = factory.createInstance<IComponent> (id);
    require (plugin && plugin->initialize (static_cast<IHostApplication*> (&host)) == kResultOk,
             "initialize");
    require (host.timer, "start idle processing without opening the editor");
    FUnknownPtr<IAudioProcessor> audio (plugin);
    FUnknownPtr<IEditController> controller (plugin);
    require (audio && controller, "get VST3 interfaces");
    ParameterInfo info {};
    require (controller->getParameterInfo (0, info) == kResultOk
                 && (info.flags & ParameterInfo::kIsBypass), "host bypass parameter");
    const ParamID bypass = info.id;

    const auto parse = [&] (ParamID tag, TChar* text, double& value) {
        return controller->getParamValueByString (tag, text, value) == kResultTrue;
    };
    String128 milliseconds = STR16 ("12.5 ms");
    String128 bpm = STR16 ("135.5 BPM");
    String128 wrongUnit = STR16 ("12 seconds");
    String128 invalidNumber = STR16 ("oops");
    double normalized = -1.0;
    check (parse (kFixedLatencyParam, milliseconds, normalized)
               && std::abs (normalized - 12.5 / kFixedLatencyMax) < 1.e-9,
           "host parses the editor's latency unit");
    check (parse (kManualBpmParam, bpm, normalized)
               && std::abs (controller->normalizedParamToPlain (kManualBpmParam, normalized) - 135.5) < 1.e-9,
           "host parses the editor's BPM unit");
    check (! parse (kFixedLatencyParam, wrongUnit, normalized), "host rejects wrong latency units");
    check (! parse (kManualBpmParam, invalidNumber, normalized), "host rejects invalid BPM");
    check (! parse (kMasterOutputParam, invalidNumber, normalized), "host rejects invalid output level");

    constexpr int frames = 512;
    constexpr auto precision = std::is_same_v<Sample, float> ? kSample32 : kSample64;
    ProcessSetup setup { kRealtime, precision, frames, 44100.0 };
    auto invalid = setup;
    invalid.sampleRate = std::numeric_limits<double>::quiet_NaN();
    check (audio->setupProcessing (invalid) != kResultOk, "reject a non-finite rate");
    invalid = setup;
    invalid.maxSamplesPerBlock = -1;
    check (audio->setupProcessing (invalid) != kResultOk, "reject a negative buffer size");
    require (audio->setupProcessing (setup) == kResultOk, "set up audio");
    plugin->activateBus (kAudio, kInput, 0, true);
    plugin->activateBus (kAudio, kOutput, 0, true);
    plugin->setActive (true);
    audio->setProcessing (true);

    std::array<Sample, frames> left {}, right {}, outL {}, outR {};
    Sample* in[] { left.data(), right.data() };
    Sample* out[] { outL.data(), outR.data() };
    AudioBusBuffers input, output;
    input.numChannels = output.numChannels = 2;
    if constexpr (precision == kSample32)
    {
        input.channelBuffers32 = in;
        output.channelBuffers32 = out;
    }
    else
    {
        input.channelBuffers64 = in;
        output.channelBuffers64 = out;
    }
    ParameterChanges changes;
    ProcessData data;
    data.symbolicSampleSize = precision;
    data.inputs = &input;
    data.outputs = &output;
    data.numInputs = data.numOutputs = 1;
    data.numSamples = frames;
    data.inputParameterChanges = &changes;
    auto point = [&] (ParamID tag, int offset, double value) {
        int32 index = 0;
        auto* queue = changes.addParameterData (tag, index);
        require (queue && queue->addPoint (offset, value, index) == kResultOk, "enqueue point");
    };
    auto run = [&] {
        require (audio->process (data) == kResultOk, "process");
        changes.clearQueue();
    };

    data.numSamples = frames + 1;
    check (audio->process (data) != kResultOk, "reject a buffer larger than the setup");
    data.numSamples = frames;
    input.numChannels = 3;
    check (audio->process (data) != kResultOk, "reject more channels than the plugin has");
    input.numChannels = 2;

    left.fill (0.25);
    right.fill (-0.5);
    output.silenceFlags = 3;
    run();
    check (left == outL && right == outR && output.silenceFlags == 0, "clear stale silence flags");
    data.numInputs = 0;
    output.silenceFlags = 0;
    run();
    check (outL[0] == 0 && outR[0] == 0 && output.silenceFlags == 3, "no reuse of detached inputs");
    data.numInputs = 1;

    plugin->activateBus (kAudio, kInput, 0, false);
    in[0] = in[1] = nullptr;
    run();
    check (outL.back() == 0 && outR.back() == 0 && output.silenceFlags == 3,
           "inactive inputs need no buffers");
    plugin->activateBus (kAudio, kOutput, 0, false);
    out[0] = out[1] = nullptr;
    run();
    plugin->activateBus (kAudio, kInput, 0, true);
    plugin->activateBus (kAudio, kOutput, 0, true);
    in[0] = left.data();
    in[1] = right.data();
    out[0] = outL.data();
    out[1] = outR.data();

    point (kMasterOutputParam, 0, 0.0);
    point (kMasterOutputParam, 7, std::numeric_limits<double>::quiet_NaN());
    data.numSamples = 0;
    run();
    data.numSamples = frames;
    run();
    run();
    check (outL.back() == 0 && outR == right && output.silenceFlags == 1, "left mute flag only");
    point (kMasterOutputParam, frames - 1, 1.0);
    run();
    check (outL[128] > 0 && outL[384] > outL[128] && outR == right,
           "interpolate from the previous value when only the ramp endpoint is supplied");
    point (kMasterOutputParam, 0, 0.0);
    run();
    point (kMasterOutputParam, 50, 0.0);
    point (kMasterOutputParam, 51, 1.0);
    point (kMasterOutputParam, 240, 1.0);
    point (kMasterOutputParam, 241, 0.0);
    run();
    check (outL[50] == 0 && outL[52] > 0 && outL[240] > outL[100]
               && outL[400] < outL[240] && outR == right,
           "start and reverse gain smoothing at the two host points");
    run();

    point (bypass, 0, 0.0);
    point (bypass, 73, 1.0);
    point (bypass, 211, 0.0);
    point (bypass, 453, 1.0);
    run();
    bool timed = outR == right;
    for (std::size_t i = 0; i < outL.size(); ++i)
        timed = timed && outL[i] == ((i >= 73 && i < 211) || i >= 453 ? left[i] : 0);
    check (timed, "honor every bypass transition at its sample offset");

    ResizableMemoryIBStream state;
    require (plugin->getState (&state) == kResultOk, "save state");
    point (bypass, 0, 0.0);
    run();
    audio->setProcessing (false);
    plugin->setActive (false);
    state.rewind();
    require (plugin->setState (&state) == kResultOk, "restore state");
    ResizableMemoryIBStream roundTrip;
    require (plugin->getState (&roundTrip) == kResultOk, "resave state");
    const auto bytes = state.take();
    check (bytes == roundTrip.take(), "bypass survives save and reload");
    plugin->setActive (true);
    audio->setProcessing (true);
    run();
    check (outL == left && outR == right, "restored bypass reaches the audio processor");
    audio->setProcessing (false);
    plugin->setActive (false);

    ResizableMemoryIBStream broken;
    broken.write (const_cast<uint8*> (bytes.data()), static_cast<int32> (bytes.size()) - 1, nullptr);
    broken.rewind();
    check (plugin->setState (&broken) != kResultOk, "reject a truncated bypass trailer");
    check (controller->getParamNormalized (bypass) == 1.0, "controller reflects restored bypass");
    point (kLatencyModeParam, 0, 1.0);
    data.numSamples = 0;
    run();
    host.timer->onTimer();
    check (audio->getLatencySamples() == 882, "fixed latency updates with the editor closed");
    plugin->setActive (true);
    audio->setProcessing (true);
    data.numSamples = frames;
    point (kLatencyModeParam, 0, 0.0);
    run();
    host.timer->onTimer();
    check (audio->getLatencySamples() == 882, "pending plan does not report early");
    data.numSamples = 220;
    run();
    check (audio->getLatencySamples() == 882, "old latency lasts until the fade boundary");
    data.numSamples = 1;
    run();
    check (audio->getLatencySamples() == 0, "plan changes at exactly five milliseconds");
    data.numSamples = frames;
    run();
    point (kLimiterParam, 50, 1.0);
    run();
    check (audio->getLatencySamples() == 66, "limiter switches inside the same host buffer");
    audio->setProcessing (false);
    plugin->setActive (false);
    plugin->terminate();
    check (! host.timer, "unregister the timer on termination");
}
} // namespace

int main (int argc, char** argv)
{
    require (argc == 2, "expected path to a VST3 bundle");
    std::string error;
    auto module = VST3::Hosting::Module::create (argv[1], error);
    require (module != nullptr, error.c_str());
    const auto& factory = module->getFactory();
    for (const auto& info : factory.classInfos())
        if (info.category() == kVstAudioEffectClass)
        {
            exercise<float> (factory, info.ID());
            exercise<double> (factory, info.ID());
            return failures != 0;
        }
    return 1;
}
