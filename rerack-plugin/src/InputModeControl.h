#pragma once

#include "ChainGridControl.h"

namespace chainui
{
class InputModeControl final : public ig::IControl
{
public:
    InputModeControl (const ig::IRECT& bounds, ChainGridControl& control);

    void Draw (ig::IGraphics& graphics) override;
    void OnMouseDown (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseOver (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseOut() override;
    void GetAccessibleNodes (ig::IAccessibleNodeList& nodes) override;
    bool OnAccessibleAction (ig::EAccessibleAction action, int nodeIdx, double value) override;

private:
    ig::IRECT buttonRect (int index) const;
    int hit (float x, float y) const;
    bool multipleSources (int from, int to) const;
    void showSourceMenu (int from, int to);

    ChainGridControl& grid;
    ig::IPopupMenu menu;
    int hover = -1;
};
} // namespace chainui
