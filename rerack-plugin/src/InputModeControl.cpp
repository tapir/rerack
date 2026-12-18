#include "InputModeControl.h"

#include <algorithm>
#include <string>

using namespace iplug;
using namespace igraphics;
using namespace chainui;

namespace
{
const IColor kLabelText (255, 146, 154, 163);
const IColor kValueText (255, 235, 238, 241);
const IColor kFieldFill (255, 22, 25, 29);
const IColor kFieldEdge (255, 48, 54, 62);
const IColor kButtonHover (255, 34, 42, 50);
const IColor kAccent (255, 66, 162, 200);
const IColor kActiveFill (255, 44, 104, 176);
const IColor kActiveHover (255, 54, 118, 194);
const IColor kActiveText (255, 240, 243, 246);
const IColor kConnectFill (255, 28, 46, 58);
const IColor kConnectHover (255, 36, 65, 82);
const IColor kPlus (255, 18, 30, 38);

rr_input_mode roleMode (const rr_channels& info, WireMask mask, int dest)
{
    const auto pins = mask & wireLane (dest);
    for (const auto& mode : kInputModes)
        if ((info.supportedModes & mode.id) && pins && rolePins (mode.id, dest) == pins)
            return mode.id;
    return RR_MODE_NONE;
}

std::string fitText (IGraphics& graphics, const IText& text, const std::string& str, float width)
{
    IRECT measured;
    if (graphics.MeasureText (text, str.c_str(), measured) <= width)
        return str;

    std::string cut = str;
    while (! cut.empty())
    {
        while (! cut.empty() && (static_cast<unsigned char> (cut.back()) & 0xc0) == 0x80)
            cut.pop_back();
        if (! cut.empty())
            cut.pop_back();

        const std::string shortened = cut + "...";
        if (cut.empty() || graphics.MeasureText (text, shortened.c_str(), measured) <= width)
            return shortened;
    }
    return "...";
}

void drawButton (IGraphics& graphics, const IRECT& rect, const char* label, bool active, bool hovered)
{
    const IColor& fill = active ? (hovered ? kActiveHover : kActiveFill)
                                : (hovered ? kButtonHover : kFieldFill);
    graphics.FillRoundRect (fill, rect, 4.f);
    if (! active)
        graphics.DrawRoundRect (hovered ? kAccent : kFieldEdge, rect.GetPadded (-0.5f), 4.f, nullptr, 1.f);

    graphics.DrawText (IText (13.f, active ? kActiveText : kValueText), label, rect);
}

void drawSource (IGraphics& graphics, const IRECT& rect, const std::string& title, bool multi,
                 bool hovered)
{
    graphics.FillRoundRect (hovered ? kButtonHover : kFieldFill, rect, 4.f);
    graphics.DrawRoundRect (hovered ? kAccent : kFieldEdge, rect.GetPadded (-0.5f), 4.f, nullptr,
                            1.f);

    const IText text = IText (12.f, kValueText).WithAlign (EAlign::Near);
    const float right = multi ? 20.f : 8.f;
    const IRECT textRect (rect.L + 8.f, rect.T, rect.R - right, rect.B);
    const std::string shown = fitText (graphics, text, title, textRect.W());
    graphics.DrawText (text, shown.c_str(), textRect);

    if (multi)
    {
        const float cx = rect.R - 12.f;
        const float cy = rect.MH();
        graphics.FillTriangle (hovered ? kAccent : kLabelText, cx - 4.f, cy - 2.f, cx + 4.f, cy - 2.f,
                               cx, cy + 3.f);
    }
}

void drawConnect (IGraphics& graphics, const IRECT& rect, const std::string& title, bool hovered)
{
    graphics.FillRoundRect (hovered ? kConnectHover : kConnectFill, rect, 5.f);
    graphics.DrawRoundRect (kAccent, rect.GetPadded (-0.5f), 5.f, nullptr, 1.f);

    const IText text = IText (13.f, kValueText).WithAlign (EAlign::Near).WithVAlign (EVAlign::Middle);
    const std::string label = "Connect input to " + title;
    const std::string shown = fitText (graphics, text, label, rect.W() - 40.f);
    IRECT measured;
    const float textWidth = graphics.MeasureText (text, shown.c_str(), measured);
    const float total = textWidth + 24.f;
    const float start = rect.MW() - total * 0.5f;
    const float cx = start + 8.f;
    const float cy = rect.MH();

    graphics.FillCircle (kAccent, cx, cy, 8.f);
    graphics.DrawLine (kPlus, cx - 3.5f, cy, cx + 3.5f, cy, nullptr, 1.5f);
    graphics.DrawLine (kPlus, cx, cy - 3.5f, cx, cy + 3.5f, nullptr, 1.5f);
    graphics.DrawText (text, shown.c_str(), IRECT (start + 24.f, rect.T, rect.R - 8.f, rect.B));
}
} // namespace

InputModeControl::InputModeControl (const IRECT& bounds, ChainGridControl& control)
: IControl (bounds), grid (control)
{
}

std::vector<InputModeControl::Field> InputModeControl::fields() const
{
    const int to = grid.handlers.selected();
    const auto& info = grid.inputs (to);
    if (to < 0 || isSourceCell (to) || info.layout == RR_INPUT_GENERATOR)
        return {};

    const auto& graph = grid.handlers.graph();
    const auto row = mRECT.GetPadded (0.f, -2.f, 0.f, -2.f);
    const int from = grid.inputSource (to);
    const bool roles = info.layout == RR_INPUT_SPECIALIZED;
    if (from < 0 && ! roles)
        return { { Action::connect, row, "Connect input", "Choose a source for " + cellTitle (graph, to) } };

    std::vector<Field> result;
    result.reserve (7);
    bool custom = false;
    int count = 0;
    for (int cell = 0; cell < kGridCells; ++cell)
        if (graph.connected (cell, to))
        {
            ++count;
            if (info.layout == RR_INPUT_MONO && graph.route (cell, to) != kWireStereo)
                custom = true;
        }

    if (roles)
    {
        for (int dest = 0; dest < 2; ++dest)
        {
            const std::string role = channelRole (dest ? info.right : info.left);
            const int src = graph.roleSource (to, dest);
            const auto mask = graph.route (src, to);
            const auto mode = roleMode (info, mask, dest);
            const auto* selected = inputMode (modePins (mode));
            const auto title = src == -2 ? "Multiple" : src < 0 ? "Choose..." : cellTitle (graph, src);
            const char* channel = selected ? selected->label (true) : src == -1 ? "None"
                                  : (mask & wireLane (dest)) == wirePins (dest) ? "Sum L+R" : "Custom";
            custom |= src == -2 || (src >= 0 && ! selected);
            const float x = row.L + (dest ? 268.f : 0.f);
            result.push_back ({ Action::roleSource, { x + 64.f, row.T, x + 178.f, row.B }, role,
                                "Replace the " + role + " feed without changing the other input.", title, dest });
            result.push_back ({ Action::roleMode, { x + 182.f, row.T, x + 256.f, row.B }, role + " channel",
                                src >= 0 ? "Select the source channel for " + role + "."
                                         : "Choose one source first.", channel, dest, mode, false, src >= 0 });
        }
    }
    else
    {
        const bool mono = info.layout == RR_INPUT_MONO;
        const auto mask = graph.route (from, to);
        const auto current = mono ? effectiveMonoMode (info, graph.cells[(std::size_t) to].monoMode)
                                  : inputMode (mask) ? inputMode (mask)->id : RR_MODE_NONE;
        if (! mono)
            custom = ! (info.supportedModes & current);
        const bool multi = count > 1;
        const auto title = mono && multi ? std::to_string (count) + " cables" : cellTitle (graph, from);
        result.push_back ({ Action::source, { row.L + 66.f, row.T, row.L + 196.f, row.B },
                            mono ? "Wet from" : "Input from",
                            mono ? "Select the wet channel after all incoming cables are mixed."
                                 : multi ? "Choose which incoming cable to edit." : title,
                            title, -1, RR_MODE_NONE, false, ! mono && multi });
        int modes = 0;
        for (const auto& mode : kInputModes)
            modes += (info.supportedModes & mode.id) != 0;
        float x = row.L + 206.f;
        const float width = (row.W() - 318.f) / static_cast<float> (std::max (1, modes));
        for (const auto& mode : kInputModes)
        {
            if (! (info.supportedModes & mode.id)) continue;
            const auto help = std::string (mode.description)
                              + (mono ? " Wet only. Dry and bypass are unchanged."
                                      : " Applies to both inputs, including dry and bypass.");
            result.push_back ({ Action::mode, { x, row.T, x + width - 3.f, row.B }, mode.label (mono),
                                help, {}, -1, mode.id, current == mode.id });
            x += width;
        }
    }
    if (count)
        result.push_back ({ Action::advanced, row.GetFromRight (104.f), custom ? "Custom..." : "Advanced...",
                            "Edit individual cable pins, including dry and bypass.", {}, -1, RR_MODE_NONE, custom });
    return result;
}

void InputModeControl::Draw (IGraphics& graphics)
{
    int index = 0;
    for (const auto& field : fields())
    {
        const bool hovered = ++index == hover && field.interactive;
        const auto& rect = field.rect;
        if (field.action == Action::connect)
            drawConnect (graphics, rect, cellTitle (grid.handlers.graph(), grid.handlers.selected()), hovered);
        else if (field.value.empty())
            drawButton (graphics, rect, field.label.c_str(), field.selected, hovered);
        else
        {
            if (field.action != Action::roleMode)
            {
                const IRECT label (rect.L - 64.f, rect.T, rect.L - 2.f, rect.B);
                graphics.DrawText (IText (12.f, kLabelText).WithAlign (EAlign::Near), field.label.c_str(), label);
            }
            drawSource (graphics, rect, field.value, field.interactive, hovered);
        }
    }
}

void InputModeControl::choose (const Field& field, int to, int step)
{
    const auto& graph = grid.handlers.graph();
    const auto& info = grid.inputs (to);
    const int dest = field.dest;
    const bool channel = field.action == Action::roleMode;
    const int src = dest < 0 ? grid.inputSource (to) : graph.roleSource (to, dest);
    const auto apply = [this, to, dest, src, action = field.action] (int tag) {
        if (to != grid.handlers.selected()) return;
        ChainGraph next = grid.handlers.graph();
        if (dest < 0)
        {
            if (! next.connected (tag, to)) return;
            if (action == Action::advanced)
                grid.openPatch (tag, to);
            else
                grid.selectInput (tag, to);
            return;
        }
        const auto& current = grid.inputs (to);
        if (current.layout != RR_INPUT_SPECIALIZED || next.roleSource (to, dest) != src) return;
        int source = src;
        auto mode = RR_MODE_NONE;
        if (action == Action::roleMode)
            mode = static_cast<rr_input_mode> (tag);
        else
        {
            source = tag == kGridCells ? -1 : tag;
            if (source == src) return;
            if (source >= 0)
            {
                mode = roleMode (current, next.route (src, to), dest);
                if (mode == RR_MODE_NONE)
                    mode = roleMode (current, modePins (current.defaultMode), dest);
            }
        }
        if (source >= 0 && ! (current.supportedModes & mode)) return;
        if (next.setRoleInput (to, dest, source, mode) && next != grid.handlers.graph()
            && grid.handlers.commit (next))
            grid.selectInput (source, to);
    };

    menu.Clear();
    std::vector<int> choices;
    int selected = -1;
    const auto add = [&] (const std::string& title, int tag, bool checked) {
        if (checked) selected = static_cast<int> (choices.size());
        choices.push_back (tag);
        const int flags = checked ? IPopupMenu::Item::kChecked : IPopupMenu::Item::kNoFlags;
        menu.AddItem (new IPopupMenu::Item (title.c_str(), flags, tag));
    };
    if (channel)
    {
        for (const auto& mode : kInputModes)
            if ((info.supportedModes & mode.id) && rolePins (mode.id, dest))
                add (mode.label (true), mode.id, mode.id == field.mode);
    }
    else
    {
        for (int cell = 0; cell < kGridCells; ++cell)
        {
            if (dest < 0 ? ! graph.connected (cell, to)
                         : (! graph.occupied (cell) && ! grid.hasCables (cell)) || ! graph.canConnect (cell, to))
                continue;
            add (cellTitle (graph, cell), cell, cell == src);
        }
        if (dest >= 0)
        {
            menu.AddSeparator();
            add ("Disconnect", kGridCells, src == -1);
        }
    }
    if (choices.empty()) return;
    if (step)
    {
        const int count = static_cast<int> (choices.size());
        apply (choices[(std::size_t) ((std::max (selected, step > 0 ? -1 : 0) + step + count) % count)]);
        return;
    }
    if (field.action == Action::advanced && choices.size() == 1)
    {
        apply (choices.front());
        return;
    }
    menu.SetFunction ([apply] (IPopupMenu* chosen) {
        if (const auto* item = chosen ? chosen->GetChosenItem() : nullptr)
            apply (item->GetTag());
    });
    GetUI()->CreatePopupMenu (*this, menu, field.rect);
}

int InputModeControl::hit (float x, float y) const
{
    int index = 0;
    for (const auto& field : fields())
    {
        ++index;
        if (field.rect.Contains (x, y)) return index;
    }
    return -1;
}

void InputModeControl::OnMouseDown (float x, float y, const IMouseMod& mod)
{
    const int index = hit (x, y);
    if (mod.R || index < 0) return;
    GetUI()->SetKeyboardFocus (this, index, false);
    OnAccessibleAction (EAccessibleAction::Click, index, 0.);
}

void InputModeControl::OnMouseOver (float x, float y, const IMouseMod& mod)
{
    IControl::OnMouseOver (x, y, mod);
    const int index = hit (x, y);
    if (index == hover) return;
    hover = index;
    SetTooltip (index >= 1 ? fields()[(std::size_t) index - 1].help.c_str() : "");
    SetDirty (false);
}

void InputModeControl::OnMouseOut()
{
    hover = -1;
    IControl::OnMouseOut();
}

void InputModeControl::GetAccessibleNodes (IAccessibleNodeList& nodes)
{
    auto& group = nodes.emplace_back();
    group.role = EAccessibleRole::Group;
    group.bounds = mRECT;
    group.label.Set ("Input routing");
    for (const auto& field : fields())
    {
        auto& node = nodes.emplace_back();
        node.role = ! field.interactive ? EAccessibleRole::Label
                    : ! field.value.empty() ? EAccessibleRole::ComboBox
                    : field.action == Action::mode ? EAccessibleRole::RadioButton : EAccessibleRole::Button;
        node.bounds = field.rect;
        node.label.Set (field.label.c_str());
        node.valueText.Set (field.value.c_str());
        node.description.Set (field.help.c_str());
        node.selected = field.selected;
        node.focusable = field.interactive;
    }
}

bool InputModeControl::OnAccessibleAction (EAccessibleAction action, int nodeIdx, double)
{
    const auto controls = fields();
    if (nodeIdx < 1 || nodeIdx > static_cast<int> (controls.size())) return false;
    const auto& field = controls[(std::size_t) nodeIdx - 1];
    if (! field.interactive) return false;
    int step = 0;
    if (action != EAccessibleAction::Click)
    {
        if (field.value.empty()) return false;
        if (action == EAccessibleAction::Increment) step = 1;
        else if (action == EAccessibleAction::Decrement) step = -1;
        else return false;
    }
    const int to = grid.handlers.selected();
    if (field.action == Action::connect)
        grid.startConnection (to, false);
    else if (field.action == Action::mode)
        grid.setMode (grid.inputSource (to), to, field.mode);
    else
        choose (field, to, step);
    return true;
}
