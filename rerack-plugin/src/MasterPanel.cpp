#include "MasterPanel.h"

#include <cmath>
#include <utility>

using namespace iplug;
using namespace igraphics;
using namespace chainui;

namespace
{
const IColor kPanelFill (255, 30, 34, 39);
const IColor kTileFill (255, 38, 43, 49);
const IColor kFieldFill (255, 22, 25, 29);
const IColor kText (255, 235, 238, 241);

const IText kFieldText = IText (12.f, kText).WithTEColors (kFieldFill, kText);

// The same measures as the knob panel's, so a master setting sits where a block knob would.
constexpr float kTileWidth = 176.f;
constexpr float kMeterWidth = 84.f;
constexpr float kFooterHeight = 40.f;
constexpr int kColumns = 6;
constexpr int kRows = 2;
} // namespace

MasterPanel::MasterPanel (const IRECT& bounds, std::vector<Item> settings, Handlers callbacks)
    : StripPanel (bounds, kStripBankControls), handlers (std::move (callbacks))
{
    for (const Item& item : settings)
    {
        if (item.param >= kMasterInputParam && item.param <= kMasterMixParam)
            stripTips[(std::size_t) stripControlOf (item.param)] = item.tooltip;
        else
            items.push_back (item);
    }
}

IRECT MasterPanel::tileRect() const
{
    return mRECT.GetFromTLHC (kTileWidth, 92.f);
}

IRECT MasterPanel::slotArea() const
{
    return IRECT (mRECT.L + kTileWidth + 12.f, mRECT.T, mRECT.R - kMeterWidth - 12.f,
                  mRECT.B - kFooterHeight);
}

IRECT MasterPanel::meterRect (int side) const
{
    const float width = kMeterWidth * 0.5f;
    return IRECT (mRECT.R - kMeterWidth + (float) side * width, mRECT.T,
                  mRECT.R - kMeterWidth + (float) (side + 1) * width, mRECT.B);
}

StripPanel::SlotRects MasterPanel::stripRects (int control, int channel) const
{
    return slotRectsIn (slotArea(), 2 * control + channel, kRows);
}

StripPanel::SlotRects MasterPanel::itemRects (int index) const
{
    return slotRectsIn (slotArea(), kColumns + index, kRows);
}

bool MasterPanel::isChoice (const Item& item)
{
    const IParam* param = GetDelegate()->GetParam (item.param);
    return param != nullptr
           && (param->Type() == IParam::kTypeBool || param->Type() == IParam::kTypeEnum);
}

int MasterPanel::itemAt (float x, float y) const
{
    for (int index = 0; index < (int) items.size() && index < kColumns; ++index)
    {
        const SlotRects rects = itemRects (index);
        if (rects.value.Contains (x, y) || rects.knob.Contains (x, y) || rects.field.Contains (x, y))
            return index;
    }

    return -1;
}

void MasterPanel::GetAccessibleNodes (IAccessibleNodeList& nodes)
{
    addNode (nodes, mRECT, "Master");
    addStripNodes (nodes, kBlockSlots);
    for (int index = 0; index < (int) items.size() && index < kColumns; ++index)
    {
        const Item& item = items[(std::size_t) index];
        const auto rects = itemRects (index);
        addNode (nodes, isChoice (item) ? rects.field : rects.value, item.name, item.param);
    }
}

void MasterPanel::Draw (IGraphics& graphics)
{
    graphics.FillRoundRect (kPanelFill, mRECT, 10.f);

    const IRECT tile = tileRect();
    graphics.FillRoundRect (kTileFill, tile, 8.f);
    graphics.DrawText (IText (14.f, kText).WithAlign (EAlign::Center), "Master", tile);

    drawStrip (graphics, kBlockSlots);
    for (int index = 0; index < (int) items.size() && index < kColumns; ++index)
    {
        const Item& item = items[(std::size_t) index];
        if (const IParam* param = GetDelegate()->GetParam (item.param))
            drawKnob (graphics, itemRects (index), item.name, isChoice (item), *param);
    }

    graphics.FillRoundRect (kTileFill, IRECT (mRECT.R - kMeterWidth, mRECT.T, mRECT.R, mRECT.B), 8.f);
    if (handlers.meterView)
    {
        const BlockView& view = handlers.meterView();
        drawMeterColumn (graphics, meterRect (MeterBank::kIn), "In", view.in, kMeterHost);
        drawMeterColumn (graphics, meterRect (MeterBank::kOut), "Out", view.out, kMeterHost);
    }
}

void MasterPanel::OnMouseOver (float x, float y, const IMouseMod& mod)
{
    IControl::OnMouseOver (x, y, mod);

    const StripTarget target = stripAt (kBlockSlots, x, y);
    if (target.control >= 0)
    {
        const char* tip = target.channel < 0 ? kLinkTooltip : stripTips[(std::size_t) target.control];
        SetTooltip (tip != nullptr ? tip : "");
        return;
    }

    const int index = itemAt (x, y);
    SetTooltip (index >= 0 ? items[(std::size_t) index].tooltip : "");
}

void MasterPanel::OnMouseDown (float x, float y, const IMouseMod& mod)
{
    focusAt (x, y);
    editItem = -1;
    if (pressStrip (kBlockSlots, x, y, mod))
        return;

    for (const int side : { MeterBank::kIn, MeterBank::kOut })
    {
        if (meterRect (side).Contains (x, y))
        {
            handlers.clearMeter (side);
            return;
        }
    }

    const int index = itemAt (x, y);
    if (index < 0)
        return;

    const Item& item = items[(std::size_t) index];
    const IParam* param = GetDelegate()->GetParam (item.param);
    if (param == nullptr)
        return;

    const SlotRects rects = itemRects (index);

    if (isChoice (item))
    {
        if (param->Type() == IParam::kTypeBool || param->NDisplayTexts() == 2)
            writeParam (item.param, param->GetNormalized() < 0.5 ? 1.0 : 0.0);
        else
            showMenu (item, rects.field);

        return;
    }

    if (rects.value.Contains (x, y))
    {
        WDL_String display;
        param->GetDisplay (display);
        editItem = index;
        GetUI()->CreateTextEntry (*this, kFieldText, rects.value, display.Get(), kNoValIdx);
        return;
    }

    beginDrag (item.param);
}

void MasterPanel::OnMouseDblClick (float x, float y, const IMouseMod&)
{
    if (resetStrip (kBlockSlots, x, y))
        return;

    const int index = itemAt (x, y);
    if (index < 0 || isChoice (items[(std::size_t) index]))
        return;

    if (! itemRects (index).knob.Contains (x, y))
        return;

    const int param = items[(std::size_t) index].param;
    if (const IParam* value = GetDelegate()->GetParam (param))
        writeParam (param, value->GetDefault (true));
}

void MasterPanel::OnTextEntryCompletion (const char* text, int)
{
    if (finishStripEntry (kBlockSlots, text))
        return;

    const int index = editItem;
    editItem = -1;
    if (index < 0 || index >= (int) items.size() || text == nullptr)
        return;

    const Item& item = items[(std::size_t) index];
    const IParam* param = GetDelegate()->GetParam (item.param);
    if (param != nullptr)
    {
        const double parsed = item.parse ? item.parse (text) : param->StringToValue (text);
        if (std::isfinite (parsed))
            writeParam (item.param, param->ToNormalized (parsed));
    }
}

void MasterPanel::showMenu (const Item& item, const IRECT& bounds)
{
    const IParam* param = GetDelegate()->GetParam (item.param);
    const int count = param->NDisplayTexts();
    const int current = param->Int();
    const int target = item.param;

    menu.Clear();
    menu.SetFunction ([this, target, count] (IPopupMenu* chosen) {
        const IPopupMenu::Item* picked = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        if (picked != nullptr && picked->GetTag() >= 0)
            writeParam (target, (double) picked->GetTag() / (double) (count - 1));
    });

    for (int choice = 0; choice < count; ++choice)
        menu.AddItem (new IPopupMenu::Item (param->GetDisplayTextAtIdx (choice),
                                            choice == current ? IPopupMenu::Item::kChecked
                                                              : IPopupMenu::Item::kNoFlags,
                                            choice));

    GetUI()->CreatePopupMenu (*this, menu, bounds);
}
