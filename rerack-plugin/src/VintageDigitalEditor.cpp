#include "VintageDigital.h"

#include "ChainEditor.h"
#include "ChainGridControl.h"
#include "IControls.h"
#include "InputModeControl.h"
#include "KnobPanel.h"
#include "MasterPanel.h"
#include "NumberText.h"
#include "ParamLayout.h"
#include "PresetLibrary.h"
#include "TapTempo.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>

using namespace iplug;
using namespace igraphics;
using namespace chainui;

struct VintageDigital::EditorState
{
    int cell = -1; // selected grid cell, -1 for none
    int page = 0;  // page of the selected block's effect
    ChainGridControl* grid = nullptr;
    KnobPanel* panel = nullptr;
    MasterPanel* master = nullptr; // shown instead of the knob panel while In or Out is selected
    IControl* prompt = nullptr; // the control a typed preset path comes back to
    ITextControl* name = nullptr;
    ITextControl* status = nullptr;
    bool showChannels = false;
    IRECT promptBounds;
    std::vector<presets::Entry> entries;
    IPopupMenu menu;
    std::string lastDir;
    std::string loadedName;
    PresetSource source;
    std::vector<std::string> notes;
    std::string description;
    bool saving = false;
    TapTempo tapper;
};

namespace
{
constexpr float kMargin = 12.f;
constexpr float kRowHeight = 24.f;
constexpr float kGridTop = 56.f;
constexpr float kGridBottom = 324.f;
constexpr float kPanelTop = 332.f;

enum ETags
{
    kDepopTag = 1,
    kBpmSourceTag,
    kHintTag,
    kManualBpmTag,
    kPresetTag,
    kPresetNameTag,
    kTapTag,
    kGridTag,
    kPanelTag,
    kInputModeTag
};

// Nonnegative tags index the factory presets.
constexpr int kLoadPresetTag = -2;
constexpr int kSavePresetTag = -3;

const char* const kHint = "Click a socket or drag between blocks to connect. Click a cable to edit its input mode. Double-click to disconnect.";

const IColor kBackground (255, 20, 23, 27);
const IColor kFieldColor (255, 32, 40, 44);
const IColor kTextColor (255, 235, 235, 235);
const IColor kDimTextColor (255, 150, 160, 165);
const IColor kAccentColor (255, 66, 162, 200);

const IText kLabelText (14.f, kTextColor, nullptr, EAlign::Near);
const IText kHintText (12.f, kDimTextColor, nullptr, EAlign::Near);
const IText kPresetNameText (12.f, kTextColor, nullptr, EAlign::Near);
const IText kFieldText = IText (14.f, kTextColor).WithTEColors (kFieldColor, kTextColor);

const IVStyle kToggleStyle = DEFAULT_STYLE.WithShowLabel (false)
                                 .WithValueText (kFieldText)
                                 .WithDrawShadows (false)
                                 .WithEmboss (false)
                                 .WithColor (kFG, kFieldColor)
                                 .WithColor (kPR, kAccentColor)
                                 .WithColor (kFR, kFieldColor);

std::string shorten (const std::string& text, std::size_t length)
{
    if (text.size() <= length)
        return text;
    std::size_t end = length - 3;
    while (end && (text[end] & 0xc0) == 0x80)
        --end;
    return text.substr (0, end) + "...";
}

std::string folderOf (const std::string& path)
{
    const std::size_t slash = path.find_last_of ('/');
    return slash == std::string::npos ? std::string() : path.substr (0, slash + 1);
}

bool inFactoryFolder (const std::string& path)
{
    const auto factory = presets::findPresetRoot (presets::modulePath());
    const auto folder = std::filesystem::path (path).parent_path();
    std::error_code error;
    return ! factory.empty() && std::filesystem::equivalent (folder.empty() ? "." : folder, factory, error);
}

std::string stemOf (const std::string& path)
{
    std::string name = path.substr (folderOf (path).size());
    if (name.size() > 5 && name.compare (name.size() - 5, 5, ".json") == 0)
        name.resize (name.size() - 5);

    return name;
}

// Where a preset came from and what it says about itself. The Linux tooltip is a single unwrapped
// line, so this stays short and the status line carries the rest.
std::string describePreset (const Preset& preset)
{
    std::string text = preset.source.bank;
    if (! preset.source.number.empty())
        text += (text.empty() ? "" : " ") + preset.source.number;

    for (const std::string& note : preset.notes)
        text += (text.empty() ? "" : " | ") + note;

    return shorten (text, 120);
}

// The top bar's tempo: what the blocks follow right now, which is the host's while DAW drives it.
// A typed number becomes Manual BPM, so it is read here rather than by a parameter's own text entry.
class BpmField final : public IControl
{
public:
    BpmField (const IRECT& bounds, std::function<double ()> tempo,
              std::function<void (double)> typed)
        : IControl (bounds), shown (std::move (tempo)), onTyped (std::move (typed))
    {
        mIgnoreMouse = false;
        mAccessibleRole = EAccessibleRole::TextInput;
    }

    void Draw (IGraphics& graphics) override
    {
        char text[32];
        formatNumber (text, sizeof (text), "%.2f", shown());
        graphics.FillRoundRect (kFieldColor, mRECT, 4.f);
        graphics.DrawText (IText (14.f, kTextColor).WithAlign (EAlign::Center), text, mRECT);
    }

    void OnMouseDown (float, float, const IMouseMod&) override
    {
        char text[32];
        formatNumber (text, sizeof (text), "%.2f", shown());
        GetUI()->CreateTextEntry (*this, kFieldText, mRECT, text, kNoValIdx);
    }

    void OnTextEntryCompletion (const char* text, int) override
    {
        if (text == nullptr)
            return;

        const double value = parseField (text, "BPM");
        if (std::isfinite (value))
            onTyped (value);
    }

private:
    std::function<double ()> shown;
    std::function<void (double)> onTyped;
};

IPopupMenu& presetFolder (IPopupMenu& parent, const std::string& name)
{
    if (name.empty())
        return parent;

    // Entries arrive in folder order, so only the last submenu can match.
    const auto* last = parent.GetItem (parent.NItems() - 1);
    if (last && last->GetSubmenu() && name == last->GetText())
        return *last->GetSubmenu();

    return *parent.AddItem (name.c_str(), new IPopupMenu())->GetSubmenu();
}

// The Presets button: a field with a drop mark that opens the menu, and the control a typed path
// returns to.
class PresetButton final : public ITextControl
{
public:
    PresetButton (const IRECT& bounds, std::function<void ()> open,
                  std::function<void (const std::string&)> typed)
        : ITextControl (bounds, "Presets", kPresetNameText, kFieldColor)
        , onOpen (std::move (open))
        , onTyped (std::move (typed))
    {
        // A label ignores the mouse by default; this one is the button that opens the menu.
        mIgnoreMouse = false;
        mAccessibleRole = EAccessibleRole::Button;
    }

    void Draw (IGraphics& graphics) override
    {
        graphics.FillRoundRect (kFieldColor, mRECT, 4.f);
        graphics.DrawText (kPresetNameText, GetStr(),
                           IRECT (mRECT.L + 8.f, mRECT.T, mRECT.R - 20.f, mRECT.B));

        const float cx = mRECT.R - 11.f;
        const float cy = mRECT.MH();
        graphics.FillTriangle (kDimTextColor, cx - 4.f, cy - 2.f, cx + 4.f, cy - 2.f, cx, cy + 3.f);
    }

    void OnMouseDown (float, float, const IMouseMod&) override { onOpen(); }
    void OnTextEntryCompletion (const char* text, int) override { onTyped (text != nullptr ? text : ""); }

private:
    std::function<void ()> onOpen;
    std::function<void (const std::string&)> onTyped;
};
} // namespace

namespace chainui
{
const IColor& familyColor (const EffectInfo& info)
{
    static const IColor colors[] {
        IColor (255, 72, 112, 162), IColor (255, 138, 96, 168), IColor (255, 170, 92, 86),
        IColor (255, 172, 130, 62), IColor (255, 164, 158, 70), IColor (255, 96, 152, 96),
        IColor (255, 70, 146, 138), IColor (255, 124, 108, 168), IColor (255, 154, 100, 128),
        IColor (255, 116, 128, 148),
    };

    const auto index = static_cast<std::size_t> (rr_family_index (info.family));
    return colors[index % std::size (colors)];
}

void fillEffectMenu (IPopupMenu& menu, int currentUnit, int currentEffect)
{
    const auto folder = [] (IPopupMenu& parent, const char* name) {
        return parent.AddItem (name, new IPopupMenu())->GetSubmenu();
    };

    menu.AddItem ("By Device", -1, IPopupMenu::Item::kTitle);
    std::array<IPopupMenu*, kUnitCount> devices {};
    for (int unit = 0; unit < kUnitCount; ++unit)
        devices[(std::size_t) unit] = folder (menu, getUnitName (unit));

    menu.AddSeparator();
    menu.AddItem ("By Category", -1, IPopupMenu::Item::kTitle);
    // Sessions store catalog indices, so group for display without reordering the effects.
    for (const char* family : rr_families)
    {
        auto* category = folder (menu, family);
        for (int unit = 0; unit < kUnitCount; ++unit)
        {
            IPopupMenu* group = nullptr;
            for (int effect = 0; effect < getEffectCount (unit); ++effect)
            {
                const auto& info = getEffectInfo (unit, effect);
                if (std::strcmp (info.family, family) != 0)
                    continue;

                if (! group)
                    group = folder (*devices[(std::size_t) unit], family);

                const int flags = unit == currentUnit && effect == currentEffect
                                      ? IPopupMenu::Item::kChecked
                                      : IPopupMenu::Item::kNoFlags;
                const int tag = effectTag (unit, effect);
                group->AddItem (new IPopupMenu::Item (info.name, flags, tag));
                const std::string label = std::string (getUnitName (unit)) + " " + info.name;
                category->AddItem (new IPopupMenu::Item (label.c_str(), flags, tag));
            }
        }
    }
    menu.RemoveEmptySubmenus();
}
} // namespace chainui


void VintageDigital::layoutEditor (IGraphics& graphics)
{
    graphics.AttachPanelBackground (kBackground);
    graphics.LoadFont ("Roboto-Regular", ROBOTO_FN);
    graphics.EnableTooltips (true);
    graphics.EnableKeyboardNavigation();

    // iPlug2's native Linux menus go through GTK, which crashes the host when GTK runs on Wayland.
    graphics.AttachPopupMenuControl (kFieldText);
    graphics.AttachTextEntryControl();
    IPopupMenuControl* popup = graphics.GetPopupMenuControl();
    popup->SetPanelColor (kFieldColor);
    popup->SetCellBackgroundColor (kAccentColor);
    popup->SetItemColor (kTextColor);
    popup->SetItemMouseoverColor (COLOR_WHITE);
    popup->SetDisabledItemColor (kDimTextColor);
    popup->SetSeparatorColor (kDimTextColor);

    if (editor == nullptr)
    {
        editor = std::make_shared<EditorState>();

        if (const char* home = std::getenv ("HOME"))
            editor->lastDir = std::string (home) + "/";
    }

    const IRECT bounds = graphics.GetBounds();
    const float right = bounds.R - kMargin;
    const float barTop = kMargin;
    const float barBottom = kMargin + kRowHeight;

    auto* presets = new PresetButton (
        IRECT (kMargin, barTop, kMargin + 92.f, barBottom), [this] { showPresetMenu(); },
        [this] (const std::string& path) {
            if (editor == nullptr)
                return;

            if (editor->saving)
                savePresetFile (path);
            else
                loadPresetFile (path, false);
        });
    graphics.AttachControl (presets, kPresetTag);
    editor->prompt = presets;
    editor->promptBounds = IRECT (kMargin + 96.f, barTop, right - 400.f, barBottom);

    auto* name = new ITextControl (IRECT (kMargin + 98.f, barTop, kMargin + 362.f, barBottom), "",
                                   kPresetNameText);
    // A label ignores the mouse, and a control the mouse ignores shows no tooltip.
    name->SetIgnoreMouse (false);
    graphics.AttachControl (name, kPresetNameTag);
    name->SetTooltip (editor->description.c_str());
    // The editor outlives the window, so it names the preset the new window opens with.
    name->SetStr (shorten (editor->loadedName, 40).c_str());
    editor->name = name;

    auto* status = new ITextControl (IRECT (kMargin, barBottom + 1.f, right, kGridTop - 5.f), kHint,
                                     kHintText);
    graphics.AttachControl (status, kHintTag);
    editor->status = status;

    const float depopLeft = kMargin + 368.f;
    graphics.AttachControl (new ITextControl (IRECT (depopLeft, barTop, depopLeft + 50.f, barBottom),
                                              "De-pop", kLabelText));

    if (auto* depop = graphics.AttachControl (new IVToggleControl (
            IRECT (depopLeft + 52.f, barTop, depopLeft + 106.f, barBottom), kDepopParam, "",
            kToggleStyle, "Off", "On"), kDepopTag))
        depop->SetTooltip ("Crossfades knob and routing changes to reduce clicks without resetting the effect.");

    const float bpmLeft = kMargin + 482.f;
    if (auto* daw = graphics.AttachControl (new IVToggleControl (
            IRECT (bpmLeft, barTop, bpmLeft + 84.f, barBottom), kBpmSourceParam, "", kToggleStyle,
            "Manual", "DAW"), kBpmSourceTag))
        daw->SetTooltip ("DAW follows the host's tempo while it plays one. Manual keeps the BPM below.");

    const float fieldLeft = bpmLeft + 92.f;
    graphics.AttachControl (new ITextControl (IRECT (fieldLeft, barTop, fieldLeft + 40.f, barBottom),
                                              "BPM", kLabelText));
    if (auto* bpm = graphics.AttachControl (
            new BpmField (IRECT (fieldLeft + 42.f, barTop, right - 56.f, barBottom),
                          [this] { return currentBpm(); }, [this] (double value) { setManualBpm (value); }),
            kManualBpmTag))
        bpm->SetTooltip ("The tempo every block follows. Typing one sets Manual BPM and leaves DAW.");

    if (auto* tap = graphics.AttachControl (new IVButtonControl (
            IRECT (right - 52.f, barTop, right, barBottom), [this] (IControl*) { tapTempo(); }, "Tap",
            kToggleStyle.WithShowLabel (true).WithLabelText (kFieldText)), kTapTag))
        tap->SetTooltip ("Tap the beat: the average of the last four taps becomes Manual BPM.");

    editor->grid = nullptr;
    editor->panel = nullptr;
    editor->master = nullptr;

    auto* grid = new ChainGridControl (IRECT (kMargin, kGridTop, right, kGridBottom), {
        [this] () -> const ChainGraph& { return getGraph(); },
        [this] (const ChainGraph& next) { return setGraph (next); },
        [this] { return editor != nullptr ? editor->cell : -1; },
        [this] (int cell) {
            if (editor == nullptr)
                return;

            if (editor->cell != cell)
            {
                editor->cell = cell;
                editor->page = 0;
            }
            setEditorStatus ("");
            refreshEditor();
        },
        [this] (const std::string& text) { setEditorStatus (text); },
        [this] (int slot) -> const BlockView& { return meters.view (slot); },
        [this] (int slot, int side) { clearMeter (slot, side); },
        [this] (int cell) { return wetChannels (cell); },
    });
    graphics.AttachControl (grid, kGridTag);
    editor->grid = grid;

    auto* panel = new KnobPanel (IRECT (kMargin, kPanelTop, right, bounds.B - kMargin), {
        [this] () -> const ChainGraph& { return getGraph(); },
        [this] (const ChainGraph& next) { return setGraph (next); },
        [this] { return editor != nullptr ? editor->cell : -1; },
        [this] { return editor != nullptr ? editor->page : 0; },
        [this] (int page) {
            if (editor != nullptr)
            {
                editor->page = page;
                refreshEditor();
            }
        },
        [this] (int slot, int knob) { return syncView (slot, knob); },
        [this] (int slot, int knob, int note) {
            const bool set = setSyncNote (slot, knob, note);
            if (set)
                markDirty();

            return set;
        },
        [this] (int slot) { return blockTempo (slot); },
        [this] { return currentBpm(); },
        [this] (int slot, const BlockTempo& tempo) {
            const bool set = setBlockTempo (slot, tempo);
            if (set)
                markDirty();

            return set;
        },
        [this] (int slot, int knob) { return tempoReport (slot, knob); },
        [this] (int slot) -> const BlockView& { return meters.view (slot); },
        [this] (int slot, int side) { clearMeter (slot, side); },
    });
    graphics.AttachControl (panel, kPanelTag);
    editor->panel = panel;

    // A setting takes the next slot of the panel: add one here to grow it.
    auto* masterPanel = new MasterPanel (
        IRECT (kMargin, kPanelTop, right, bounds.B - kMargin),
        {
            { "Input", kMasterInputParam,
              "Level into the chain. The In meter reads what the chain receives.",
              [] (const char* text) { return parseStrip (kStripInput, text); } },
            { "Mix", kMasterMixParam,
              "The chain's output against the input, delayed to line up with it. 0 % passes the input.",
              [] (const char* text) { return parseStrip (kStripMix, text); } },
            { "Output", kMasterOutputParam, "Level to the host, ahead of the limiter.",
              [] (const char* text) { return parseStrip (kStripOutput, text); } },
            { "Limiter", kLimiterParam,
              "Peak limiter on the output, ceiling -0.3 dBFS. Its 1.5 ms lookahead counts toward Fixed Latency." },
            { "Latency", kLatencyModeParam,
              "Fixed pads the total delay, including the limiter, up to Fixed Latency." },
            { "Fixed Latency", kFixedLatencyParam,
              "The latency Fixed reports. A graph that needs more reports its own and says so.",
              parseFixedLatency },
            { "Converters", kConvertersParam,
              "Rate converters between the host and each unit. Studio is linear phase and the "
              "longest latency. Live is minimum phase: the same response, a fraction of the "
              "latency, and delay that grows towards high frequencies." },
            { "Song Lock", kSongLockParam,
              "Locks the modulation of the effects that have one to the host's song position, so "
              "a loop sounds the same on every pass. Off leaves it free-running." },
        },
        {
            [this] () -> const BlockView& { return meters.view (MeterBank::kMaster); },
            [this] (int side) { clearMeter (MeterBank::kMaster, side); },
        });
    graphics.AttachControl (masterPanel);
    editor->master = masterPanel;

    const float bottom = bounds.B - kMargin;
    graphics.AttachControl (new InputModeControl (IRECT (kMargin + 8.f, bottom - 34.f, right - 244.f, bottom - 6.f),
                                                  *grid), kInputModeTag);
    refreshEditor();
    reportUnplayable();
}

// The editor state outlives the window and its controls do not. The host's content scale can create
// the next window's graphics before its layout runs, so a live GetUI() does not vouch for them.
void VintageDigital::OnUIClose()
{
    if (editor == nullptr)
        return;

    editor->grid = nullptr;
    editor->panel = nullptr;
    editor->master = nullptr;
    editor->prompt = nullptr;
    editor->name = nullptr;
    editor->status = nullptr;
}

void VintageDigital::checkSelection (const ChainGraph& next)
{
    if (! editor || editor->cell < 0 || isFixedCell (editor->cell))
        return;

    const int cell = editor->cell;
    const auto& before = getGraph().cells[(std::size_t) cell];
    const auto& after = next.cells[(std::size_t) cell];
    if (before.unit != after.unit || before.effect != after.effect)
        editor->page = 0;
    if (getGraph().hasEffect (cell) && ! next.hasEffect (cell))
        editor->cell = -1;
}

void VintageDigital::refreshEditor()
{
    if (editor == nullptr || GetUI() == nullptr)
        return;

    if (auto* field = GetUI()->GetControlWithTag (kManualBpmTag))
        field->SetDirty (false);
    if (editor->grid != nullptr)
        editor->grid->SetDirty (false);

    if (editor->showChannels && editor->status != nullptr && editor->grid)
    {
        const auto hint = editor->grid->channelHint (editor->cell);
        if (hint.empty())
            setEditorStatus ("");
        else if (hint != editor->status->GetStr())
            editor->status->SetStr (hint.c_str());
    }

    const bool showMaster = editor->cell >= 0 && isFixedCell (editor->cell);
    if (auto* modes = GetUI()->GetControlWithTag (kInputModeTag))
    {
        const auto* info = wetChannels (editor->cell);
        const bool show = editor->cell >= 0 && ! isSourceCell (editor->cell)
                          && (! info || info->layout != RR_INPUT_GENERATOR);
        if (modes->IsHidden() == show)
            modes->Hide (! show);
        if (show)
            modes->SetDirty (false);
    }

    if (editor->panel != nullptr)
    {
        editor->panel->Hide (showMaster);
        editor->panel->SetDirty (false);
    }

    if (editor->master != nullptr)
    {
        if (editor->master->IsHidden() != ! showMaster)
            editor->master->Hide (! showMaster);

        if (showMaster)
            editor->master->SetDirty (false);
    }
}

void VintageDigital::clearMeter (int slot, int side)
{
    meters.clear (slot, side);
    refreshEditor();
}

void VintageDigital::markDirty()
{
    // Besides the parameters, the host saves the graph and the sync notes, which it cannot see change.
    if (auto* handler = GetComponentHandler())
        if (Steinberg::FUnknownPtr<Steinberg::Vst::IComponentHandler2> handler2 { handler })
            handler2->setDirty (true);
}

void VintageDigital::setEditorStatus (const std::string& text)
{
    if (editor == nullptr || GetUI() == nullptr || editor->status == nullptr)
        return;

    editor->showChannels = text.empty() && getGraph().hasEffect (editor->cell);
    editor->status->SetStr (text.empty() ? kHint : text.c_str());
    editor->status->SetDirty (false);
}

void VintageDigital::writeParamFromUI (int param, double normalized)
{
    BeginInformHostOfParamChangeFromUI (param);
    SendParameterValueFromUI (param, normalized);
    EndInformHostOfParamChangeFromUI (param);
    SendParameterValueFromDelegate (param, normalized, true);
}

void VintageDigital::tapTempo()
{
    if (editor == nullptr)
        return;

    const double now = std::chrono::duration<double> (
                           std::chrono::steady_clock::now().time_since_epoch()).count();
    const double bpm = editor->tapper.tap (now);
    if (bpm <= 0.0)
    {
        setEditorStatus ("Tap again to set the tempo.");
        return;
    }

    setManualBpm (bpm);

    char text[96];
    formatNumber (text, sizeof (text), "Tap tempo: %.1f BPM", GetParam (kManualBpmParam)->Value());
    setEditorStatus (text);
}

void VintageDigital::showPresetMenu()
{
    if (editor == nullptr || editor->prompt == nullptr)
        return;

    if (editor->entries.empty())
        editor->entries = presets::scanPresets (presets::findPresetRoot (presets::modulePath()));

    editor->menu.Clear();
    editor->menu.SetFunction ([this] (IPopupMenu* chosen) {
        const IPopupMenu::Item* item = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        if (item == nullptr || editor == nullptr)
            return;

        const int tag = item->GetTag();
        if (tag == kLoadPresetTag || tag == kSavePresetTag)
        {
            promptPresetPath (tag == kSavePresetTag);
            return;
        }

        if (tag >= 0 && (std::size_t) tag < editor->entries.size())
            loadPresetFile (editor->entries[(std::size_t) tag].path, true);
    });

    editor->menu.AddItem (
        new IPopupMenu::Item ("Load From File...", IPopupMenu::Item::kNoFlags, kLoadPresetTag));
    editor->menu.AddItem (
        new IPopupMenu::Item ("Save To File...", IPopupMenu::Item::kNoFlags, kSavePresetTag));

    if (editor->entries.empty())
    {
        editor->menu.AddItem (new IPopupMenu::Item ("No factory presets found",
                                                    IPopupMenu::Item::kDisabled, -1));
    }
    else
    {
        editor->menu.AddSeparator();
        for (std::size_t i = 0; i < editor->entries.size(); ++i)
        {
            const auto& entry = editor->entries[i];
            auto& device = presetFolder (editor->menu, entry.device);
            auto& bank = presetFolder (device, entry.bank);
            bank.AddItem (new IPopupMenu::Item (entry.label.c_str(), IPopupMenu::Item::kNoFlags,
                                                static_cast<int> (i)));
        }
    }

    GetUI()->CreatePopupMenu (*editor->prompt, editor->menu, editor->prompt->GetRECT());
}

void VintageDigital::promptPresetPath (bool save)
{
    if (editor == nullptr || editor->prompt == nullptr)
        return;

    editor->saving = save;
    std::string text = editor->lastDir;

    // After the folder: a bare name would land in the host's working directory.
    if (save)
        text += presets::fileStem (editor->loadedName) + ".json";

    GetUI()->CreateTextEntry (*editor->prompt, kFieldText, editor->promptBounds, text.c_str(), kNoValIdx);
}

void VintageDigital::loadPresetFile (const std::string& path, bool strict)
{
    if (editor == nullptr)
        return;

    if (path.empty())
        return;

    std::string text;
    if (! presets::readText (path, text))
    {
        setEditorStatus ("Cannot read " + path);
        return;
    }

    // The name, source and notes come from the same read that then applies the preset.
    Preset preset;
    PresetDiagnostics diagnostics;
    if (! readPreset (text, strict, preset, diagnostics))
    {
        setEditorStatus (path + ": " + diagnostics.error);
        return;
    }

    std::string error;
    if (! loadPreset (preset, error))
    {
        setEditorStatus ("Cannot load " + preset.name + ": " + error);
        return;
    }

    // Factory choices must not redirect a user's next save into the plugin bundle.
    if (! strict && ! inFactoryFolder (path))
        editor->lastDir = folderOf (path);
    setPresetLabel (preset);

    std::string status = "Loaded " + preset.name;
    if (! diagnostics.warnings.empty())
        status += ": " + std::to_string (diagnostics.warnings.size()) + " warning(s), first: "
                  + diagnostics.warnings.front();
    else if (! preset.notes.empty())
        status += ": " + preset.notes.front();

    setEditorStatus (shorten (status, 150));
}

void VintageDigital::savePresetFile (const std::string& path, bool confirmed)
{
    if (editor == nullptr || path.empty() || ! editor->prompt || ! GetUI())
        return;

    std::error_code error;
    if (inFactoryFolder (path))
    {
        setEditorStatus ("Choose a folder outside the factory presets.");
        return;
    }

    if (! confirmed && std::filesystem::is_regular_file (path, error))
    {
        editor->menu.Clear();
        editor->menu.SetFunction ([this, path] (IPopupMenu* menu) {
            const auto* item = menu ? menu->GetChosenItem() : nullptr;
            if (item && item->GetTag() == 1)
                savePresetFile (path, true);
        });
        editor->menu.AddItem (new IPopupMenu::Item ("Cancel", IPopupMenu::Item::kNoFlags, 0));
        const auto replace = "Replace " + shorten (std::filesystem::path (path).filename().string(), 56);
        editor->menu.AddItem (new IPopupMenu::Item (replace.c_str(), IPopupMenu::Item::kNoFlags, 1));
        GetUI()->CreatePopupMenu (*editor->prompt, editor->menu, editor->promptBounds);
        return;
    }

    const ChainGraph& current = getGraph();
    Preset preset = presetFromGraph (current, [this, &current] (int slot, int knob) {
        for (int cell = 0; cell < kGridCells; ++cell)
        {
            const GridBlock& block = current.cells[(std::size_t) cell];
            if (! current.hasEffect (cell) || block.slot != slot)
                continue;

            const EffectInfo& info = getEffectInfo (block.unit, block.effect);
            if (knob >= info.knobCount)
                return 0;

            const IParam* param = GetParam (blockKnobParam (slot, knob));
            return param != nullptr ? knobRaw (info.knobs[knob], param->Value()) : info.knobs[knob].def;
        }

        return 0;
    }, [this] (int slot) {
        return readStrip (slot);
    }, [this] (int slot, int knob) { return syncView (slot, knob).note; },
        [this] (int slot) { return blockTempo (slot); });

    preset.name = presets::savedName (stemOf (path), editor->loadedName);
    preset.source = editor->source;
    preset.notes = editor->notes;
    preset.bpmSource = GetParam (kBpmSourceParam)->Int();
    preset.hasManualBpm = true;
    preset.manualBpm = GetParam (kManualBpmParam)->Value();
    preset.master = readStrip (kBlockSlots);
    preset.hasMasterMix = true;

    if (! presets::writeText (path, writePreset (preset)))
    {
        setEditorStatus ("Cannot write " + path);
        return;
    }

    editor->lastDir = folderOf (path);
    setPresetLabel (preset);
    setEditorStatus ((confirmed ? "Replaced " : "Saved ") + path);
}

void VintageDigital::setPresetLabel (const Preset& preset)
{
    editor->loadedName = preset.name;
    editor->source = preset.source;
    editor->notes = preset.notes;
    editor->description = describePreset (preset);
    if (editor->name)
    {
        editor->name->SetStr (shorten (preset.name, 40).c_str());
        editor->name->SetTooltip (editor->description.c_str());
        editor->name->SetDirty (false);
    }
}
