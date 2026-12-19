#pragma once

#include "ChainGridControl.h"

#include <vector>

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
    struct Field
    {
        rr_input_mode mode = RR_MODE_NONE;
        ig::IRECT rect;
        std::string label;
        std::string help;
        bool selected = false;
    };

    std::vector<Field> fields() const;
    int hit (float x, float y) const;

    ChainGridControl& grid;
    int hover = -1;
};
} // namespace chainui
