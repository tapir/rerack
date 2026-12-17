#pragma once

#include "ParamLayout.h"
#include "StripPanel.h"

#include <array>
#include <functional>
#include <vector>

namespace chainui
{
// The master strip occupies the first row. Other plugin settings fill the second row in order.
class MasterPanel final : public StripPanel
{
public:
    struct Item
    {
        const char* name = "";
        int param = -1;
        const char* tooltip = "";
        double (*parse) (const char* text) = nullptr; // a knob's typed text, else the parameter's own
    };

    struct Handlers
    {
        std::function<const BlockView& ()> meterView;
        std::function<void (int side)> clearMeter;
    };

    MasterPanel (const ig::IRECT& bounds, std::vector<Item> items, Handlers handlers);

    void Draw (ig::IGraphics& graphics) override;
    void GetAccessibleNodes (ig::IAccessibleNodeList& nodes) override;
    void OnMouseOver (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseDown (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseDblClick (float x, float y, const ig::IMouseMod& mod) override;
    void OnTextEntryCompletion (const char* text, int valIdx) override;

private:
    ig::IRECT tileRect() const;
    ig::IRECT slotArea() const;
    ig::IRECT meterRect (int side) const;
    SlotRects stripRects (int control, int channel) const override;
    SlotRects itemRects (int index) const;
    int itemAt (float x, float y) const;
    bool isChoice (const Item& item);
    void showMenu (const Item& item, const ig::IRECT& bounds);

    std::array<const char*, kStripBankControls> stripTips {};
    std::vector<Item> items;
    Handlers handlers;
    int editItem = -1;
};
} // namespace chainui
