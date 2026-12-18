#include "InputModeControl.h"

#include <iterator>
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

constexpr int kSource = 1;
constexpr int kFirstMode = 2;
constexpr int kAdvanced = kFirstMode + std::size (kInputModes);
constexpr float kModeWidths[] = { 64.f, 50.f, 56.f, 80.f, 54.f };
constexpr const char* kModeTips[] = {
    "Stereo: L to L, R to R. Includes dry and bypass.",
    "Left: copy L to both inputs. Includes dry and bypass.",
    "Right: copy R to both inputs. Includes dry and bypass.",
    "Sum L+R: both channels sum at unity into both inputs; can be louder. Includes dry and bypass.",
    "Swap: L to R, R to L. Includes dry and bypass.",
};
static_assert (std::size (kModeTips) == std::size (kInputModes));
static_assert (std::size (kModeWidths) == std::size (kInputModes));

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

IRECT InputModeControl::buttonRect (int index) const
{
    const auto row = mRECT.GetPadded (0.f, -2.f, 0.f, -2.f);
    if (index == kSource)
        return { row.L + 66.f, row.T, row.L + 196.f, row.B };
    if (index == kAdvanced)
        return row.GetFromRight (114.f);
    float x = row.L + 206.f;
    for (int i = kFirstMode; i < index; ++i)
        x += kModeWidths[i - kFirstMode] + 2.f;
    return { x, row.T, x + kModeWidths[index - kFirstMode], row.B };
}

int InputModeControl::hit (float x, float y) const
{
    if (grid.inputSource (grid.handlers.selected()) < 0)
        return kSource;
    for (int i = kSource; i <= kAdvanced; ++i)
        if (buttonRect (i).Contains (x, y))
            return i;
    return -1;
}

bool InputModeControl::multipleSources (int from, int to) const
{
    for (int cell = 0; cell < kGridCells; ++cell)
        if (cell != from && grid.handlers.graph().connected (cell, to))
            return true;
    return false;
}

void InputModeControl::showSourceMenu (int from, int to)
{
    const auto& graph = grid.handlers.graph();
    menu.Clear();
    menu.SetFunction ([this, to] (IPopupMenu* chosen) {
        const auto* item = chosen ? chosen->GetChosenItem() : nullptr;
        if (item && grid.handlers.graph().connected (item->GetTag(), to))
            grid.selectInput (item->GetTag(), to);
    });
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! graph.connected (cell, to))
            continue;
        const int flags = cell == from ? IPopupMenu::Item::kChecked : IPopupMenu::Item::kNoFlags;
        menu.AddItem (new IPopupMenu::Item (cellTitle (graph, cell).c_str(), flags, cell));
    }
    GetUI()->CreatePopupMenu (*this, menu, buttonRect (kSource));
}

void InputModeControl::Draw (IGraphics& graphics)
{
    const auto& graph = grid.handlers.graph();
    const int to = grid.handlers.selected();
    const int from = grid.inputSource (to);
    if (from < 0)
    {
        drawConnect (graphics, mRECT.GetPadded (0.f, -2.f, 0.f, -2.f), cellTitle (graph, to), hover == kSource);
        return;
    }

    graphics.DrawText (IText (13.f, kLabelText).WithAlign (EAlign::Near), "Input from", mRECT.GetFromLeft (64.f));
    const bool multi = multipleSources (from, to);
    drawSource (graphics, buttonRect (kSource), cellTitle (graph, from), multi, multi && hover == kSource);
    const auto mask = graph.route (from, to);
    for (int i = kFirstMode; i < kAdvanced; ++i)
    {
        const auto& mode = kInputModes[i - kFirstMode];
        drawButton (graphics, buttonRect (i), mode.name, mode.mask == mask, hover == i);
    }
    const bool custom = ! inputMode (mask);
    drawButton (graphics, buttonRect (kAdvanced), custom ? "Custom..." : "Advanced...", custom, hover == kAdvanced);
}

void InputModeControl::OnMouseDown (float x, float y, const IMouseMod& mod)
{
    const int index = hit (x, y);
    if (mod.R || index < 0)
        return;
    GetUI()->SetKeyboardFocus (this, index, false);
    OnAccessibleAction (EAccessibleAction::Click, index, 0.);
}

void InputModeControl::OnMouseOver (float x, float y, const IMouseMod& mod)
{
    IControl::OnMouseOver (x, y, mod);
    const int index = hit (x, y);
    if (index == hover)
        return;
    hover = index;
    IAccessibleNodeList nodes;
    GetAccessibleNodes (nodes);
    SetTooltip (index >= 0 ? nodes[static_cast<std::size_t> (index)].description.Get() : "");
    SetDirty (false);
}

void InputModeControl::OnMouseOut()
{
    hover = -1;
    IControl::OnMouseOut();
}

void InputModeControl::GetAccessibleNodes (IAccessibleNodeList& nodes)
{
    const auto& graph = grid.handlers.graph();
    const int to = grid.handlers.selected();
    const int from = grid.inputSource (to);
    auto& group = nodes.emplace_back();
    group.role = EAccessibleRole::Group;
    group.bounds = mRECT;
    group.label.Set ("Input routing");

    auto& source = nodes.emplace_back();
    if (from < 0)
    {
        source.role = EAccessibleRole::Button;
        source.bounds = mRECT;
        source.label.Set ("Connect input");
        source.description.Set (("Choose a source for " + cellTitle (graph, to)).c_str());
        source.focusable = true;
        return;
    }
    const bool multi = multipleSources (from, to);
    source.role = multi ? EAccessibleRole::ComboBox : EAccessibleRole::Label;
    source.bounds = buttonRect (kSource);
    source.label.Set ("Input source");
    source.valueText.Set (cellTitle (graph, from).c_str());
    source.description.Set (multi ? "Choose which incoming cable to edit." : source.valueText.Get());
    source.focusable = multi;

    const auto mask = graph.route (from, to);
    for (int i = kFirstMode; i < kAdvanced; ++i)
    {
        const auto& mode = kInputModes[i - kFirstMode];
        auto& node = nodes.emplace_back();
        node.role = EAccessibleRole::RadioButton;
        node.bounds = buttonRect (i);
        node.label.Set (mode.name);
        node.description.Set (kModeTips[i - kFirstMode]);
        node.selected = mode.mask == mask;
        node.focusable = true;
    }
    auto& advanced = nodes.emplace_back();
    advanced.role = EAccessibleRole::Button;
    advanced.bounds = buttonRect (kAdvanced);
    advanced.label.Set (! inputMode (mask) ? "Custom routing" : "Advanced routing");
    advanced.description.Set ("Edit individual channels and pins.");
    advanced.focusable = true;
}

bool InputModeControl::OnAccessibleAction (EAccessibleAction action, int nodeIdx, double)
{
    const int to = grid.handlers.selected();
    const int from = grid.inputSource (to);
    if (nodeIdx == kSource && from >= 0 && multipleSources (from, to))
    {
        if (action == EAccessibleAction::Click)
            showSourceMenu (from, to);
        else if (action == EAccessibleAction::Increment || action == EAccessibleAction::Decrement)
        {
            const int step = action == EAccessibleAction::Increment ? 1 : -1;
            int next = from;
            do
                next = (next + step + kGridCells) % kGridCells;
            while (! grid.handlers.graph().connected (next, to));
            grid.selectInput (next, to);
        }
        else
            return false;
    }
    else if (action != EAccessibleAction::Click)
        return false;
    else if (nodeIdx == kSource && from < 0)
        grid.startConnection (to, false);
    else if (from >= 0 && nodeIdx >= kFirstMode && nodeIdx < kAdvanced)
        grid.setRoute (from, to, kInputModes[nodeIdx - kFirstMode].mask);
    else if (from >= 0 && nodeIdx == kAdvanced)
        grid.openPatch (from, to);
    else
        return false;
    return true;
}
