// Headless VST3 host: loads a bundle, runs audio in real time, opens the editor in an X11 window,
// optionally replays an input script, and writes PNG screenshots of the editor window.
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/utility/memoryibstream.h"

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <execinfo.h>
#include <png.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;
using Clock = std::chrono::steady_clock;

namespace
{
std::atomic<const char*> gStage {"startup"};
pthread_t gMainThread;
bool gVerbose = false;

void stage (const char* name)
{
    gStage = name;
    if (gVerbose)
        fprintf (stderr, "[vst3shot] %s\n", name);
}

[[noreturn]] void fail (const std::string& message)
{
    fprintf (stderr, "vst3shot: %s (stage: %s)\n", message.c_str(), gStage.load());
    fflush (stderr);
    _exit (1);
}

void printBacktrace()
{
    void* frames[64];
    const int count = backtrace (frames, 64);
    backtrace_symbols_fd (frames, count, STDERR_FILENO);
}

void onCrash (int sig)
{
    char line[128];
    const int n = snprintf (line, sizeof line, "\nvst3shot: signal %d (%s) in stage: %s\n", sig,
                            strsignal (sig), gStage.load());
    if (write (STDERR_FILENO, line, (size_t) n) < 0)
        _exit (128 + sig);
    printBacktrace();
    _exit (128 + sig);
}

void onWatchdogProbe (int)
{
    static const char msg[] = "vst3shot: main thread stack at watchdog timeout:\n";
    if (write (STDERR_FILENO, msg, sizeof msg - 1) < 0)
        return;
    printBacktrace();
}

struct Options
{
    std::string bundle;
    std::string out;
    std::string stateIn;
    std::string stateOut;
    std::string script;
    std::string signal = "sine";
    int waitMs = 1500;
    int lingerMs = 0;
    int timeoutMs = 60000;
    int block = 512;
    double rate = 48000;
    double bpm = 120;
    double freq = 1000;
    double levelDb = -12;
};

const char* const kUsage =
    "usage: vst3shot <bundle.vst3> [options]\n"
    "  --out <png>            final screenshot (default vst3shot.png when no --script)\n"
    "  --wait <ms>            time before the final screenshot (default 1500)\n"
    "  --script <file>        input script run after the final screenshot\n"
    "  --signal <kind>        silence | sine | pink | white (default sine)\n"
    "  --freq <hz>            sine frequency (default 1000)\n"
    "  --level <dBFS>         signal level (default -12)\n"
    "  --rate <hz>            sample rate (default 48000)\n"
    "  --block <frames>       block size (default 512)\n"
    "  --bpm <tempo>          transport tempo (default 120)\n"
    "  --state <file>         raw IComponent state restored before the editor opens\n"
    "  --save-state <file>    write IComponent::getState after the run\n"
    "  --linger <ms>          keep audio and the plugin's timers running after the editor closes\n"
    "  --timeout <ms>         watchdog, prints the stuck stage and exits 124 (default 60000)\n"
    "  --verbose              log each stage\n";

Options parseOptions (int argc, char** argv)
{
    Options o;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc)
                fail ("missing value for " + a);
            return argv[++i];
        };
        if (a == "--out") o.out = value();
        else if (a == "--wait") o.waitMs = std::stoi (value());
        else if (a == "--script") o.script = value();
        else if (a == "--signal") o.signal = value();
        else if (a == "--freq") o.freq = std::stod (value());
        else if (a == "--level") o.levelDb = std::stod (value());
        else if (a == "--rate") o.rate = std::stod (value());
        else if (a == "--block") o.block = std::stoi (value());
        else if (a == "--bpm") o.bpm = std::stod (value());
        else if (a == "--state") o.stateIn = value();
        else if (a == "--save-state") o.stateOut = value();
        else if (a == "--linger") o.lingerMs = std::stoi (value());
        else if (a == "--timeout") o.timeoutMs = std::stoi (value());
        else if (a == "--verbose") gVerbose = true;
        else if (a.rfind ("--", 0) == 0) fail ("unknown option " + a + "\n" + kUsage);
        else if (o.bundle.empty()) o.bundle = a;
        else fail ("unexpected argument " + a);
    }
    if (o.bundle.empty())
        fail (std::string ("no bundle given\n") + kUsage);
    if (o.signal != "silence" && o.signal != "sine" && o.signal != "pink" && o.signal != "white")
        fail ("unknown --signal " + o.signal);
    if (o.block < 1 || o.rate < 1000 || o.waitMs < 0 || o.lingerMs < 0)
        fail ("bad --block, --rate, --wait or --linger");
    if (o.out.empty() && o.script.empty())
        o.out = "vst3shot.png";
    return o;
}

//------------------------------------------------------------------------
// Host object: application context, component handler, plug frame and Linux run loop in one.
//------------------------------------------------------------------------
class Host final : public IHostApplication,
                   public IComponentHandler,
                   public IComponentHandler2,
                   public IPlugFrame,
                   public Linux::IRunLoop
{
public:
    using Pending = std::unordered_map<ParamID, ParamValue>;

    Host() : app (owned (new HostApplication)) {}

    FUnknown* context() { return static_cast<IHostApplication*> (this); }

    tresult PLUGIN_API queryInterface (const TUID iid, void** obj) override
    {
        QUERY_INTERFACE (iid, obj, FUnknown::iid, IHostApplication)
        QUERY_INTERFACE (iid, obj, IHostApplication::iid, IHostApplication)
        QUERY_INTERFACE (iid, obj, IComponentHandler::iid, IComponentHandler)
        QUERY_INTERFACE (iid, obj, IComponentHandler2::iid, IComponentHandler2)
        QUERY_INTERFACE (iid, obj, IPlugFrame::iid, IPlugFrame)
        QUERY_INTERFACE (iid, obj, Linux::IRunLoop::iid, Linux::IRunLoop)
        return app->queryInterface (iid, obj);
    }
    uint32 PLUGIN_API addRef() override { return 1000; }
    uint32 PLUGIN_API release() override { return 1000; }

    tresult PLUGIN_API getName (String128 name) override { return app->getName (name); }
    tresult PLUGIN_API createInstance (TUID cid, TUID iid, void** obj) override
    {
        return app->createInstance (cid, iid, obj);
    }

    tresult PLUGIN_API beginEdit (ParamID) override { return kResultOk; }
    tresult PLUGIN_API endEdit (ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit (ParamID id, ParamValue value) override
    {
        std::lock_guard<std::mutex> lock (mutex);
        toProcessor[id] = value;
        return kResultOk;
    }
    tresult PLUGIN_API restartComponent (int32 flags) override
    {
        if (gVerbose)
            fprintf (stderr, "[vst3shot] restartComponent(0x%x) ignored\n", flags);
        return kResultOk;
    }
    tresult PLUGIN_API setDirty (TBool) override { return kResultOk; }
    tresult PLUGIN_API requestOpenEditor (FIDString) override { return kResultOk; }
    tresult PLUGIN_API startGroupEdit() override { return kResultOk; }
    tresult PLUGIN_API finishGroupEdit() override { return kResultOk; }

    tresult PLUGIN_API resizeView (IPlugView* view, ViewRect* rect) override
    {
        if (resizing || ! rect || ! display)
            return kInvalidArgument;
        resizing = true;
        XResizeWindow (display, window, (unsigned) rect->getWidth(), (unsigned) rect->getHeight());
        XSync (display, False);
        ViewRect size = *rect;
        view->onSize (&size);
        resizing = false;
        return kResultTrue;
    }

    tresult PLUGIN_API registerEventHandler (Linux::IEventHandler* h, Linux::FileDescriptor fd) override
    {
        if (! h || fd < 0)
            return kInvalidArgument;
        handlers.push_back ({h, fd});
        return kResultOk;
    }
    tresult PLUGIN_API unregisterEventHandler (Linux::IEventHandler* h) override
    {
        handlers.erase (std::remove_if (handlers.begin(), handlers.end(),
                                        [h] (const Handler& e) { return e.handler == h; }),
                        handlers.end());
        return kResultOk;
    }
    tresult PLUGIN_API registerTimer (Linux::ITimerHandler* h, Linux::TimerInterval ms) override
    {
        if (! h || ms == 0)
            return kInvalidArgument;
        timers.push_back ({h, std::chrono::milliseconds (ms), Clock::now() + std::chrono::milliseconds (ms)});
        return kResultOk;
    }
    tresult PLUGIN_API unregisterTimer (Linux::ITimerHandler* h) override
    {
        timers.erase (std::remove_if (timers.begin(), timers.end(),
                                      [h] (const Timer& e) { return e.handler == h; }),
                      timers.end());
        return kResultOk;
    }

    // Runs registered handlers and timers (plus the X connection and controller updates) for ms.
    void pump (int ms)
    {
        const auto end = Clock::now() + std::chrono::milliseconds (ms);
        do
            pumpOnce (end);
        while (Clock::now() < end);
    }

    Pending takeToProcessor()
    {
        std::lock_guard<std::mutex> lock (mutex);
        return std::exchange (toProcessor, {});
    }
    void addFromProcessor (ParamID id, ParamValue value)
    {
        std::lock_guard<std::mutex> lock (mutex);
        fromProcessor[id] = value;
    }

    Display* display = nullptr;
    Window window = 0;
    IEditController* controller = nullptr;

private:
    struct Handler { Linux::IEventHandler* handler; int fd; };
    struct Timer
    {
        Linux::ITimerHandler* handler = nullptr;
        std::chrono::milliseconds interval {};
        Clock::time_point next {};
    };

    void pumpOnce (Clock::time_point end)
    {
        std::vector<pollfd> fds;
        for (const auto& h : handlers)
            fds.push_back ({h.fd, POLLIN, 0});
        const size_t handlerCount = fds.size();
        if (display)
            fds.push_back ({ConnectionNumber (display), POLLIN, 0});

        auto wake = std::min (end, Clock::now() + std::chrono::milliseconds (16));
        for (const auto& t : timers)
            wake = std::min (wake, t.next);
        const auto wait = std::chrono::duration_cast<std::chrono::milliseconds> (wake - Clock::now());
        poll (fds.data(), (nfds_t) fds.size(), (int) std::max<long long> (0, wait.count()));

        // Handlers may unregister each other while dispatching, so re-check membership.
        const auto snapshot = handlers;
        for (size_t i = 0; i < handlerCount; ++i)
        {
            if (! (fds[i].revents & (POLLIN | POLLERR | POLLHUP)))
                continue;
            const bool live = std::any_of (handlers.begin(), handlers.end(),
                                           [&] (const Handler& h) {
                                               return h.handler == snapshot[i].handler && h.fd == snapshot[i].fd;
                                           });
            if (live)
                snapshot[i].handler->onFDIsSet (snapshot[i].fd);
        }

        const auto now = Clock::now();
        const auto due = timers;
        for (const auto& t : due)
        {
            const bool live = std::any_of (timers.begin(), timers.end(),
                                           [&] (const Timer& e) { return e.handler == t.handler; });
            if (! live || t.next > now)
                continue;
            for (auto& e : timers)
                if (e.handler == t.handler)
                    e.next = now + e.interval;
            t.handler->onTimer();
        }

        if (display)
            while (XPending (display))
            {
                XEvent event;
                XNextEvent (display, &event);
            }

        Pending updates;
        {
            std::lock_guard<std::mutex> lock (mutex);
            updates = std::exchange (fromProcessor, {});
        }
        if (controller)
            for (const auto& [id, value] : updates)
                controller->setParamNormalized (id, value);
    }

    IPtr<HostApplication> app;
    std::vector<Handler> handlers;
    std::vector<Timer> timers;
    std::mutex mutex;
    Pending toProcessor;
    Pending fromProcessor;
    bool resizing = false;
};

//------------------------------------------------------------------------
// Test signal and real-time audio thread
//------------------------------------------------------------------------
class SignalGenerator
{
public:
    SignalGenerator (const Options& o)
    : kind (o.signal), amp (std::pow (10.0, o.levelDb / 20.0)), phaseStep (2.0 * M_PI * o.freq / o.rate)
    {
    }

    float next()
    {
        if (kind == "sine")
        {
            const double v = amp * std::sin (phase);
            phase = std::fmod (phase + phaseStep, 2.0 * M_PI);
            return (float) v;
        }
        if (kind == "white")
            return (float) (amp * uniform (rng));
        if (kind == "pink")
        {
            // Paul Kellet's economy filter; the 0.11 gain keeps peaks near the nominal level.
            const double w = uniform (rng);
            b0 = 0.99886 * b0 + w * 0.0555179;
            b1 = 0.99332 * b1 + w * 0.0750759;
            b2 = 0.96900 * b2 + w * 0.1538520;
            b3 = 0.86650 * b3 + w * 0.3104856;
            b4 = 0.55000 * b4 + w * 0.5329522;
            b5 = -0.7616 * b5 - w * 0.0168980;
            const double pink = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362;
            b6 = w * 0.115926;
            return (float) (amp * 0.11 * pink);
        }
        return 0.f;
    }

private:
    std::string kind;
    double amp;
    double phaseStep;
    double phase = 0;
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    std::mt19937 rng {12345};
    std::uniform_real_distribution<double> uniform {-1.0, 1.0};
};

class AudioThread
{
public:
    AudioThread (IAudioProcessor* p, Host& h, const Options& o, int32 paramCount)
    : processor (p), host (h), opts (o), inChanges (paramCount + 16), outChanges (paramCount + 16)
    {
    }

    void start() { thread = std::thread ([this] { run(); }); }
    void stop()
    {
        stopFlag = true;
        if (thread.joinable())
            thread.join();
    }
    uint64_t blocks() const { return blockCount; }

private:
    void run()
    {
        processor->setProcessing (true);
        SignalGenerator generator (opts);
        std::vector<float> left ((size_t) opts.block), right ((size_t) opts.block);
        std::vector<float> outLeft ((size_t) opts.block), outRight ((size_t) opts.block);
        float* inChannels[2] = {left.data(), right.data()};
        float* outChannels[2] = {outLeft.data(), outRight.data()};

        AudioBusBuffers input {};
        input.numChannels = 2;
        input.channelBuffers32 = inChannels;
        AudioBusBuffers output {};
        output.numChannels = 2;
        output.channelBuffers32 = outChannels;
        EventList inEvents (4), outEvents (4);

        ProcessContext context {};
        context.sampleRate = opts.rate;
        context.tempo = opts.bpm;
        context.timeSigNumerator = 4;
        context.timeSigDenominator = 4;

        ProcessData data {};
        data.processMode = kRealtime;
        data.symbolicSampleSize = kSample32;
        data.numSamples = opts.block;
        data.numInputs = 1;
        data.numOutputs = 1;
        data.inputs = &input;
        data.outputs = &output;
        data.inputParameterChanges = &inChanges;
        data.outputParameterChanges = &outChanges;
        data.inputEvents = &inEvents;
        data.outputEvents = &outEvents;
        data.processContext = &context;

        const auto blockDuration = std::chrono::nanoseconds ((long long) (1e9 * opts.block / opts.rate));
        auto deadline = Clock::now();
        const auto begin = deadline;
        int64 position = 0;

        while (! stopFlag)
        {
            for (int i = 0; i < opts.block; ++i)
                left[(size_t) i] = right[(size_t) i] = generator.next();

            inChanges.clearQueue();
            outChanges.clearQueue();
            for (const auto& [id, value] : host.takeToProcessor())
            {
                int32 index = 0;
                if (auto* queue = inChanges.addParameterData (id, index))
                    queue->addPoint (0, value, index);
            }

            context.state = ProcessContext::kPlaying | ProcessContext::kTempoValid |
                            ProcessContext::kTimeSigValid | ProcessContext::kProjectTimeMusicValid |
                            ProcessContext::kBarPositionValid | ProcessContext::kSystemTimeValid |
                            ProcessContext::kContTimeValid;
            context.projectTimeSamples = position;
            context.continousTimeSamples = position;
            context.projectTimeMusic = (double) position / opts.rate * opts.bpm / 60.0;
            context.barPositionMusic = std::floor (context.projectTimeMusic / 4.0) * 4.0;
            context.systemTime = std::chrono::duration_cast<std::chrono::nanoseconds> (Clock::now() - begin).count();

            if (processor->process (data) != kResultOk && ! warned.exchange (true))
                fprintf (stderr, "vst3shot: process() did not return kResultOk\n");

            for (int32 i = 0; i < outChanges.getParameterCount(); ++i)
                if (auto* queue = outChanges.getParameterData (i))
                {
                    const int32 points = queue->getPointCount();
                    int32 offset = 0;
                    ParamValue value = 0;
                    if (points > 0 && queue->getPoint (points - 1, offset, value) == kResultOk)
                        host.addFromProcessor (queue->getParameterId(), value);
                }

            position += opts.block;
            ++blockCount;
            deadline += blockDuration;
            const auto now = Clock::now();
            if (deadline < now - std::chrono::milliseconds (100))
                deadline = now;
            std::this_thread::sleep_until (deadline);
        }
        processor->setProcessing (false);
    }

    IAudioProcessor* processor;
    Host& host;
    Options opts;
    ParameterChanges inChanges, outChanges;
    std::thread thread;
    std::atomic<bool> stopFlag {false};
    std::atomic<bool> warned {false};
    std::atomic<uint64_t> blockCount {0};
};

//------------------------------------------------------------------------
// Screenshots and synthetic input
//------------------------------------------------------------------------
void writePng (XImage* image, const std::string& path)
{
    FILE* file = fopen (path.c_str(), "wb");
    if (! file)
        fail ("cannot write " + path);
    png_structp png = png_create_write_struct (PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png_create_info_struct (png);
    if (setjmp (png_jmpbuf (png)))
        fail ("libpng failed writing " + path);
    png_init_io (png, file);
    png_set_IHDR (png, info, (png_uint_32) image->width, (png_uint_32) image->height, 8,
                  PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                  PNG_FILTER_TYPE_DEFAULT);
    png_write_info (png, info);

    auto shiftOf = [] (unsigned long mask) { int s = 0; while (mask && ! (mask & 1)) { mask >>= 1; ++s; } return s; };
    const int rs = shiftOf (image->red_mask), gs = shiftOf (image->green_mask), bs = shiftOf (image->blue_mask);
    std::vector<png_byte> row ((size_t) image->width * 3);
    for (int y = 0; y < image->height; ++y)
    {
        for (int x = 0; x < image->width; ++x)
        {
            const unsigned long p = XGetPixel (image, x, y);
            row[(size_t) x * 3 + 0] = (png_byte) ((p & image->red_mask) >> rs);
            row[(size_t) x * 3 + 1] = (png_byte) ((p & image->green_mask) >> gs);
            row[(size_t) x * 3 + 2] = (png_byte) ((p & image->blue_mask) >> bs);
        }
        png_write_row (png, row.data());
    }
    png_write_end (png, info);
    png_destroy_write_struct (&png, &info);
    fclose (file);
}

class Input
{
public:
    Input (Host& h) : host (h) {}

    void screenshot (const std::string& path)
    {
        XWindowAttributes attrs;
        XGetWindowAttributes (host.display, host.window, &attrs);
        XImage* image = XGetImage (host.display, host.window, 0, 0, (unsigned) attrs.width,
                                   (unsigned) attrs.height, AllPlanes, ZPixmap);
        if (! image)
            fail ("XGetImage failed");
        writePng (image, path);
        XDestroyImage (image);
        fprintf (stderr, "vst3shot: wrote %s (%dx%d)\n", path.c_str(), attrs.width, attrs.height);
    }

    void moveTo (int x, int y)
    {
        Window child;
        int rx = 0, ry = 0;
        XTranslateCoordinates (host.display, host.window, DefaultRootWindow (host.display), x, y, &rx, &ry, &child);
        XTestFakeMotionEvent (host.display, DefaultScreen (host.display), rx, ry, 0);
        flush (30);
        placed = true;
    }
    void button (unsigned b, bool down)
    {
        XTestFakeButtonEvent (host.display, b, down, 0);
        flush (down ? 40 : 60);
    }
    void click (unsigned b, int x, int y)
    {
        moveTo (x, y);
        button (b, true);
        button (b, false);
    }
    void doubleClick (int x, int y)
    {
        click (1, x, y);
        click (1, x, y);
    }
    void drag (int x1, int y1, int x2, int y2)
    {
        moveTo (x1, y1);
        button (1, true);
        for (int i = 1; i <= 10; ++i)
            moveTo (x1 + (x2 - x1) * i / 10, y1 + (y2 - y1) * i / 10);
        button (1, false);
    }

    // "ctrl+shift+a", "Return": modifiers are held around the final key.
    void key (const std::string& spec)
    {
        if (! placed)
            moveTo (200, 200);
        std::vector<KeyCode> held;
        std::string name = spec;
        for (size_t plus; (plus = name.find ('+')) != std::string::npos && plus + 1 < name.size();)
        {
            const std::string mod = name.substr (0, plus);
            name = name.substr (plus + 1);
            const char* sym = mod == "ctrl" ? "Control_L" : mod == "shift" ? "Shift_L" : mod == "alt" ? "Alt_L" : mod == "super" ? "Super_L" : nullptr;
            if (! sym)
                fail ("unknown modifier " + mod);
            held.push_back (XKeysymToKeycode (host.display, XStringToKeysym (sym)));
        }
        const KeySym sym = XStringToKeysym (name.c_str());
        if (sym == NoSymbol)
            fail ("unknown key " + name);
        tap (sym, held);
    }
    void type (const std::string& text)
    {
        if (! placed)
            moveTo (200, 200);
        for (char c : text)
        {
            char s[2] = {c, 0};
            KeySym sym = c == ' ' ? XK_space : XStringToKeysym (s);
            if (sym == NoSymbol)
                sym = (KeySym) (unsigned char) c;
            tap (sym, {});
        }
    }

private:
    void tap (KeySym sym, std::vector<KeyCode> held)
    {
        const KeyCode code = XKeysymToKeycode (host.display, sym);
        if (! code)
            fail ("no keycode for keysym " + std::to_string (sym));
        if (XkbKeycodeToKeysym (host.display, code, 0, 0) != sym)
            held.push_back (XKeysymToKeycode (host.display, XK_Shift_L));
        for (KeyCode m : held)
            XTestFakeKeyEvent (host.display, m, True, 0);
        XTestFakeKeyEvent (host.display, code, True, 0);
        flush (30);
        XTestFakeKeyEvent (host.display, code, False, 0);
        for (auto it = held.rbegin(); it != held.rend(); ++it)
            XTestFakeKeyEvent (host.display, *it, False, 0);
        flush (30);
    }
    void flush (int ms)
    {
        XFlush (host.display);
        host.pump (ms);
    }

    Host& host;
    bool placed = false;
};

void runScript (const std::string& path, Host& host, Input& input)
{
    std::ifstream file (path);
    if (! file)
        fail ("cannot read script " + path);
    std::string line;
    int lineNo = 0;
    while (std::getline (file, line))
    {
        ++lineNo;
        std::istringstream words (line);
        std::string cmd;
        if (! (words >> cmd) || cmd[0] == '#')
            continue;
        auto bad = [&] { fail (path + ":" + std::to_string (lineNo) + ": bad command: " + line); };
        auto ints = [&] (int n) {
            std::vector<int> v ((size_t) n);
            for (int& x : v)
                if (! (words >> x))
                    bad();
            return v;
        };
        fprintf (stderr, "vst3shot: script> %s\n", line.c_str());
        if (cmd == "wait") host.pump (ints (1)[0]);
        else if (cmd == "click" || cmd == "rclick") { auto v = ints (2); input.click (cmd == "click" ? 1 : 3, v[0], v[1]); }
        else if (cmd == "dblclick") { auto v = ints (2); input.doubleClick (v[0], v[1]); }
        else if (cmd == "drag") { auto v = ints (4); input.drag (v[0], v[1], v[2], v[3]); }
        else if (cmd == "key") { std::string k; if (! (words >> k)) bad(); input.key (k); }
        else if (cmd == "type") { std::string rest; std::getline (words >> std::ws, rest); input.type (rest); }
        else if (cmd == "shot") { std::string name; if (! (words >> name)) bad(); host.pump (150); input.screenshot (name); }
        else bad();
    }
}

std::vector<char> readFile (const std::string& path)
{
    std::ifstream file (path, std::ios::binary);
    if (! file)
        fail ("cannot read " + path);
    return {std::istreambuf_iterator<char> (file), {}};
}

} // namespace

int main (int argc, char** argv)
{
    gMainThread = pthread_self();
    for (int sig : {SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL})
        signal (sig, onCrash);
    signal (SIGUSR1, onWatchdogProbe);

    const Options opts = parseOptions (argc, argv);

    std::thread ([timeout = opts.timeoutMs] {
        std::this_thread::sleep_for (std::chrono::milliseconds (timeout));
        fprintf (stderr, "vst3shot: watchdog timeout after %d ms in stage: %s\n", timeout, gStage.load());
        pthread_kill (gMainThread, SIGUSR1);
        std::this_thread::sleep_for (std::chrono::milliseconds (300));
        _exit (124);
    }).detach();

    stage ("opening display");
    Host host;
    host.display = XOpenDisplay (nullptr);
    if (! host.display)
        fail ("cannot open X display (run through vst3shot.sh)");
    int eventBase, errorBase, major, minor;
    if (! XTestQueryExtension (host.display, &eventBase, &errorBase, &major, &minor))
        fail ("X server lacks the XTEST extension");

    stage ("loading module");
    std::string error;
    auto module = VST3::Hosting::Module::create (opts.bundle, error);
    if (! module)
        fail ("cannot load " + opts.bundle + ": " + error);

    stage ("creating component");
    const auto& factory = module->getFactory();
    IPtr<IComponent> component;
    IPtr<IEditController> controller;
    for (const auto& info : factory.classInfos())
    {
        if (info.category() != kVstAudioEffectClass)
            continue;
        component = factory.createInstance<IComponent> (info.ID());
        if (component)
        {
            fprintf (stderr, "vst3shot: %s %s by %s\n", info.name().c_str(), info.version().c_str(), info.vendor().c_str());
            break;
        }
    }
    if (! component)
        fail ("no audio effect component in " + opts.bundle);

    stage ("initializing component");
    if (component->initialize (host.context()) != kResultOk)
        fail ("component->initialize failed");

    stage ("creating controller");
    const bool single = (controller = FUnknownPtr<IEditController> (component)) != nullptr;
    if (! single)
    {
        TUID controllerClass {};
        if (component->getControllerClassId (controllerClass) != kResultTrue)
            fail ("component has no controller class");
        controller = factory.createInstance<IEditController> (VST3::UID::fromTUID (controllerClass));
        if (! controller)
            fail ("cannot create controller");
        stage ("initializing controller");
        if (controller->initialize (host.context()) != kResultOk)
            fail ("controller->initialize failed");
    }
    host.controller = controller;
    controller->setComponentHandler (&host);

    stage ("connecting");
    FUnknownPtr<IConnectionPoint> componentPoint (component), controllerPoint (controller);
    if (! single && componentPoint && controllerPoint)
    {
        componentPoint->connect (controllerPoint);
        controllerPoint->connect (componentPoint);
    }

    stage ("bus setup");
    FUnknownPtr<IAudioProcessor> processor (component);
    if (! processor)
        fail ("component is not an IAudioProcessor");
    SpeakerArrangement stereo = SpeakerArr::kStereo;
    if (processor->setBusArrangements (&stereo, 1, &stereo, 1) != kResultTrue)
        fprintf (stderr, "vst3shot: warning: setBusArrangements(stereo) not accepted\n");
    SpeakerArrangement actual = 0;
    if (processor->getBusArrangement (kInput, 0, actual) != kResultOk || actual != stereo)
        fail ("input bus 0 is not stereo");
    if (processor->getBusArrangement (kOutput, 0, actual) != kResultOk || actual != stereo)
        fail ("output bus 0 is not stereo");
    component->activateBus (kAudio, kInput, 0, true);
    component->activateBus (kAudio, kOutput, 0, true);

    if (! opts.stateIn.empty())
    {
        stage ("restoring state");
        const auto bytes = readFile (opts.stateIn);
        ResizableMemoryIBStream componentStream, controllerStream;
        componentStream.write ((void*) bytes.data(), (int32) bytes.size(), nullptr);
        controllerStream.write ((void*) bytes.data(), (int32) bytes.size(), nullptr);
        componentStream.rewind();
        controllerStream.rewind();
        if (component->setState (&componentStream) != kResultOk)
            fprintf (stderr, "vst3shot: warning: component->setState did not return kResultOk\n");
        if (controller->setComponentState (&controllerStream) != kResultOk)
            fprintf (stderr, "vst3shot: warning: controller->setComponentState did not return kResultOk\n");
    }

    stage ("setting up processing");
    ProcessSetup setup {kRealtime, kSample32, opts.block, opts.rate};
    if (processor->setupProcessing (setup) != kResultOk)
        fail ("setupProcessing failed");
    if (component->setActive (true) != kResultOk)
        fail ("setActive(true) failed");

    stage ("starting audio");
    AudioThread audio (processor, host, opts, controller->getParameterCount());
    audio.start();

    stage ("creating editor");
    IPtr<IPlugView> view = owned (controller->createView (ViewType::kEditor));
    if (! view)
        fail ("controller has no editor view");
    if (view->isPlatformTypeSupported (kPlatformTypeX11EmbedWindowID) != kResultTrue)
        fail ("editor does not support X11EmbedWindowID");
    ViewRect size;
    if (view->getSize (&size) != kResultOk)
        fail ("view->getSize failed");

    stage ("attaching editor");
    host.window = XCreateSimpleWindow (host.display, DefaultRootWindow (host.display), 0, 0,
                                       (unsigned) size.getWidth(), (unsigned) size.getHeight(), 0, 0,
                                       BlackPixel (host.display, DefaultScreen (host.display)));
    XMapWindow (host.display, host.window);
    XSync (host.display, False);
    view->setFrame (&host);
    if (view->attached ((void*) (uintptr_t) host.window, kPlatformTypeX11EmbedWindowID) != kResultOk)
        fail ("view->attached failed");

    stage ("running editor");
    host.pump (opts.waitMs);
    Input input (host);
    if (! opts.out.empty() || opts.script.empty())
        input.screenshot (opts.out);
    if (! opts.script.empty())
    {
        stage ("running script");
        runScript (opts.script, host, input);
    }

    if (! opts.stateOut.empty())
    {
        stage ("saving state");
        ResizableMemoryIBStream stream;
        if (component->getState (&stream) != kResultOk)
            fail ("component->getState failed");
        std::ofstream out (opts.stateOut, std::ios::binary);
        out.write ((const char*) stream.getData(), (std::streamsize) stream.getCursor());
        if (! out)
            fail ("cannot write " + opts.stateOut);
        fprintf (stderr, "vst3shot: wrote %s (%zu bytes)\n", opts.stateOut.c_str(), stream.getCursor());
    }

    stage ("closing editor");
    view->removed();
    view->setFrame (nullptr);
    view = nullptr;
    XDestroyWindow (host.display, host.window);
    XSync (host.display, False);

    // A DAW keeps the plugin processing, and its idle timer running, with the editor closed.
    if (opts.lingerMs > 0)
    {
        stage ("lingering with the editor closed");
        host.pump (opts.lingerMs);
    }

    stage ("stopping audio");
    audio.stop();
    fprintf (stderr, "vst3shot: processed %llu blocks\n", (unsigned long long) audio.blocks());

    stage ("terminating");
    component->setActive (false);
    if (! single && componentPoint && controllerPoint)
    {
        componentPoint->disconnect (controllerPoint);
        controllerPoint->disconnect (componentPoint);
    }
    controller->setComponentHandler (nullptr);
    host.controller = nullptr;
    if (! single)
        controller->terminate();
    controller = nullptr;
    component->terminate();
    componentPoint = nullptr;
    controllerPoint = nullptr;
    processor = nullptr;
    component = nullptr;
    module = nullptr;
    XCloseDisplay (host.display);
    host.display = nullptr;
    stage ("done");
    return 0;
}
