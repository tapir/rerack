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
    enum class Action { connect, source, mode, roleSource, roleMode, advanced };
    struct Field
    {
        Action action;
        ig::IRECT rect;
        std::string label;
        std::string help;
        std::string value {};
        int dest = -1;
        rr_input_mode mode = RR_MODE_NONE;
        bool selected = false;
        bool interactive = true;
    };

    std::vector<Field> fields() const;
    int hit (float x, float y) const;
    void choose (const Field& field, int to, int step);

    ChainGridControl& grid;
    ig::IPopupMenu menu;
    int hover = -1;
};
} // namespace chainui
