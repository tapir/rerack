#include "InputModeControl.h"

#include "EffectCatalog.h"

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

constexpr float kLabelWidth = 74.f;
constexpr float kButtonGap = 4.f;

void drawButton (IGraphics& graphics, const IRECT& rect, const char* label, bool active, bool hovered)
{
    const IColor& fill = active ? (hovered ? kActiveHover : kActiveFill)
                                : (hovered ? kButtonHover : kFieldFill);
    graphics.FillRoundRect (fill, rect, 4.f);
    if (! active)
        graphics.DrawRoundRect (hovered ? kAccent : kFieldEdge, rect.GetPadded (-0.5f), 4.f, nullptr,
                                1.f);

    graphics.DrawText (IText (13.f, active ? kActiveText : kValueText), label, rect);
}
} // namespace

InputModeControl::InputModeControl (const IRECT& bounds, ChainGridControl& control)
: IControl (bounds), grid (control)
{
}

std::vector<InputModeControl::Field> InputModeControl::fields() const
{
    const int cell = grid.handlers.selected();
    const auto& graph = grid.handlers.graph();
    if (cell < 0 || ! graph.hasEffect (cell))
        return {};

    const rr_channels* wet = grid.wetInfo (cell);
    if (wet == nullptr)
        return {};

    std::vector<const InputMode*> modes;
    for (const auto& mode : kInputModes)
        if (wet->supportedModes & mode.id)
            modes.push_back (&mode);
    if (modes.empty())
        return {};

    const auto row = mRECT.GetPadded (0.f, -2.f, 0.f, -2.f);
    const float left = row.L + kLabelWidth;
    const float width = (row.R - left - kButtonGap * (float) (modes.size() - 1))
                        / (float) modes.size();
    const auto current = effectiveWetMode (*wet, graph.cells[(std::size_t) cell].wetMode);

    std::vector<Field> result;
    result.reserve (modes.size());
    float x = left;
    for (const InputMode* mode : modes)
    {
        result.push_back ({ mode->id, { x, row.T, x + width, row.B }, mode->name,
                            mode->help (*wet), current == mode->id });
        x += width + kButtonGap;
    }
    return result;
}

void InputModeControl::Draw (IGraphics& graphics)
{
    const auto controls = fields();
    if (controls.empty())
        return;

    const auto row = mRECT.GetPadded (0.f, -2.f, 0.f, -2.f);
    const IRECT labelRect (row.L + 2.f, row.T, row.L + kLabelWidth - 4.f, row.B);
    graphics.DrawText (IText (12.f, kLabelText).WithAlign (EAlign::Near), "Wet Input", labelRect);

    int index = 0;
    for (const auto& field : controls)
    {
        const bool hovered = ++index == hover;
        drawButton (graphics, field.rect, field.label.c_str(), field.selected, hovered);
    }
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
    const auto controls = fields();
    SetTooltip (index >= 1 && index <= (int) controls.size()
                    ? controls[(std::size_t) (index - 1)].help.c_str() : "");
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
    group.label.Set ("Wet Input");
    for (const auto& field : fields())
    {
        auto& node = nodes.emplace_back();
        node.role = EAccessibleRole::RadioButton;
        node.bounds = field.rect;
        node.label.Set (field.label.c_str());
        node.description.Set (field.help.c_str());
        node.selected = field.selected;
        node.focusable = true;
    }
}

bool InputModeControl::OnAccessibleAction (EAccessibleAction action, int nodeIdx, double)
{
    if (action != EAccessibleAction::Click || nodeIdx < 1)
        return false;
    const auto controls = fields();
    if (nodeIdx > (int) controls.size())
        return false;
    grid.setWetMode (grid.handlers.selected(), controls[(std::size_t) (nodeIdx - 1)].mode);
    return true;
}
