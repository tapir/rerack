#include "KnobPanel.h"

#include "BlockStrip.h"
#include "ChainEditor.h"
#include "NumberText.h"
#include "ParamLayout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace iplug;
using namespace igraphics;
using namespace chainui;

namespace
{
const IColor kPanelFill (255, 30, 34, 39);
const IColor kTileFill (255, 38, 43, 49);
const IColor kFieldFill (255, 22, 25, 29);
const IColor kFieldEdge (255, 48, 54, 62);
const IColor kPageFill (255, 38, 43, 49);
const IColor kPageCurrent (255, 58, 66, 76);
const IColor kText (255, 235, 238, 241);
const IColor kDimText (255, 146, 154, 163);
const IColor kArc (255, 66, 162, 200);
const IColor kKnobFill (255, 26, 29, 34);
const IColor kKnobEdge (255, 56, 63, 72);
const IColor kSyncOn (255, 38, 104, 134);
const IColor kSyncClamped (255, 164, 122, 36);
const IColor kMeterFill (255, 112, 210, 150);
const IColor kClip (255, 226, 52, 52);
const IColor kLsbMark (255, 66, 162, 200);

const IText kFieldText = IText (12.f, kText).WithTEColors (kFieldFill, kText);

const char* const kTrimTooltip =
    "Trim: raises what the effect sees and lowers the block's output by as much. Double-click resets.";

constexpr float kTileWidth = 176.f;
constexpr float kStripWidth = 144.f;
constexpr float kMeterWidth = 84.f;
constexpr float kFooterHeight = 40.f;
constexpr float kPi = 3.14159265f;
constexpr float kPageRow = 30.f;
} // namespace

StripPanel::StripPanel (const IRECT& bounds, int controls)
    : IControl (bounds), stripControls (controls)
{
    SetTextEntryLength (16);
}

KnobPanel::KnobPanel (const IRECT& bounds, Handlers callbacks)
    : StripPanel (bounds, kStripControls), handlers (std::move (callbacks))
{
}

KnobPanel::Block KnobPanel::block() const
{
    Block selected;
    const ChainGraph& graph = handlers.graph();
    const int cell = handlers.selected();

    if (cell < 0 || ! graph.hasEffect (cell))
        return selected;

    const GridBlock& gridBlock = graph.cells[(std::size_t) cell];
    selected.info = &getEffectInfo (gridBlock.unit, gridBlock.effect);
    selected.unit = gridBlock.unit;
    selected.effect = gridBlock.effect;
    selected.slot = gridBlock.slot;
    selected.layout.build (*selected.info);
    selected.page = std::clamp (handlers.page(), 0, std::max (0, selected.layout.count - 1));
    return selected;
}

IRECT KnobPanel::tileRect() const
{
    return mRECT.GetFromTLHC (kTileWidth, 92.f);
}

IRECT KnobPanel::typeRect() const
{
    const IRECT tile = tileRect();
    return IRECT (tile.L + 8.f, tile.B - 36.f, tile.R - 8.f, tile.B - 8.f);
}

IRECT KnobPanel::pagesRect() const
{
    return IRECT (mRECT.L, tileRect().B + 8.f, mRECT.L + kTileWidth, mRECT.B - kFooterHeight);
}

// Pages run down a column, then the next.
// shortcut: 12 pages fit (two columns of six), upgrade when a catalog effect has more.
IRECT KnobPanel::pageRect (int index) const
{
    const IRECT pages = pagesRect();
    const float width = 0.5f * (pages.W() - 4.f);
    const float left = pages.L + (float) (index / kPageRows) * (width + 4.f);
    const float top = pages.T + (float) (index % kPageRows) * kPageRow;
    return IRECT (left, top, left + width, top + kPageRow - 4.f);
}

IRECT KnobPanel::knobArea() const
{
    return IRECT (mRECT.L + kTileWidth + 12.f, mRECT.T, mRECT.R - kMeterWidth - kStripWidth - 12.f,
                  mRECT.B - kFooterHeight);
}

IRECT KnobPanel::stripArea() const
{
    return IRECT (mRECT.R - kMeterWidth - kStripWidth - 4.f, mRECT.T, mRECT.R - kMeterWidth - 4.f,
                  mRECT.B - kFooterHeight);
}

IRECT KnobPanel::meterArea() const
{
    return IRECT (mRECT.R - kMeterWidth, mRECT.T, mRECT.R, mRECT.B - kFooterHeight);
}

IRECT KnobPanel::meterRect (int side) const
{
    const IRECT area = meterArea();
    const float width = area.W() * 0.5f;
    return IRECT (area.L + (float) side * width, area.T, area.L + (float) (side + 1) * width, area.B);
}

IRECT KnobPanel::footerRect() const
{
    return mRECT.GetFromBottom (kFooterHeight);
}

// The tempo chip sits in the footer of the strip's column.
IRECT KnobPanel::tempoRect() const
{
    const IRECT area = stripArea();
    const IRECT footer = footerRect();
    return IRECT (area.L + 2.f, footer.MH() - 8.f, area.R - 2.f, footer.MH() + 8.f);
}

int KnobPanel::rowCount (const Block& selected) const
{
    return selected.currentPage().count > kKnobColumns ? kKnobRows : 1;
}

KnobPanel::SlotRects KnobPanel::slotRects (int index, int rows) const
{
    return slotRectsIn (knobArea(), index, rows);
}

StripPanel::SlotRects StripPanel::slotRectsIn (const IRECT& area, int index, int rows)
{
    const float columnWidth = area.W() / (float) kKnobColumns;
    const float rowHeight = area.H() / (float) rows;
    const float cx = area.L + ((float) (index % kKnobColumns) + 0.5f) * columnWidth;
    // 104 is the value box, knob and label stacked.
    const float top = area.T + (float) (index / kKnobColumns) * rowHeight + 0.5f * (rowHeight - 104.f);

    SlotRects rects;
    rects.value = IRECT (cx - 36.f, top, cx + 36.f, top + 22.f);
    rects.knob = IRECT (cx - 27.f, top + 30.f, cx + 27.f, top + 84.f);
    rects.label = IRECT (cx - columnWidth * 0.5f + 2.f, top + 86.f, cx + columnWidth * 0.5f - 2.f,
                         top + 104.f);
    rects.field = IRECT (cx - 38.f, top + 26.f, cx + 38.f, top + 78.f);
    rects.sync = IRECT (cx - 22.f, top + 105.f, cx + 22.f, top + 119.f);
    return rects;
}

KnobPanel::SlotRects KnobPanel::stripRects (int control, int channel) const
{
    const IRECT area = stripArea();
    const float height = area.H() / (float) kStripControls;
    const float cx = area.L + ((float) channel + 0.5f) * area.W() * 0.5f;
    const float top = area.T + (float) control * height + 0.5f * (height - 68.f);

    SlotRects rects;
    rects.value = IRECT (cx - 33.f, top, cx + 33.f, top + 16.f);
    rects.knob = IRECT (cx - 17.f, top + 19.f, cx + 17.f, top + 53.f);
    rects.label = IRECT (cx - 33.f, top + 54.f, cx + 33.f, top + 68.f);
    return rects;
}

StripPanel::StripRow StripPanel::stripRow (int slot, int control)
{
    StripRow row;
    row.channels = { stripRects (control, 0), stripRects (control, 1) };
    row.linked = GetDelegate()->GetParam (stripLinkParam (slot, control))->Bool();

    SlotRects& left = row.channels[0];
    const float cx = (left.knob.MW() + row.channels[1].knob.MW()) * 0.5f;
    const float cy = left.knob.MH();
    const double leftValue = GetDelegate()->GetParam (stripParam (slot, control, 0))->Value();
    const double rightValue = GetDelegate()->GetParam (stripParam (slot, control, 1))->Value();
    // Matching a preset value through normalized host coordinates can introduce roundoff.
    if (row.linked && std::abs (leftValue - rightValue) < 1.e-12)
    {
        row.count = 1;
        const float shift = cx - 24.f - left.knob.MW();
        left.knob.Translate (shift, 0.f);
        left.value.Translate (shift, 0.f);
        left.label.Translate (shift, 0.f);
        row.link = IRECT (cx + 19.f, cy - 10.f, cx + 61.f, cy + 10.f);
    }
    else
        row.link = IRECT (cx - 17.f, cy - 9.f, cx + 17.f, cy + 9.f);

    return row;
}

void StripPanel::addNode (IAccessibleNodeList& nodes, const IRECT& bounds, const std::string& label,
                          int param)
{
    auto& node = nodes.emplace_back();
    node.bounds = bounds;
    node.label.Set (label.c_str());
    node.focusable = nodes.size() > 1;
    node.role = node.focusable ? EAccessibleRole::Button : EAccessibleRole::Group;
    if (param >= 0)
        GetDelegate()->GetParam (param)->GetDisplay (node.valueText);
}

void StripPanel::addStripNodes (IAccessibleNodeList& nodes, int slot)
{
    for (int control = 0; control < stripControls; ++control)
    {
        const auto row = stripRow (slot, control);
        const std::string name = stripName (control);
        for (int channel = 0; channel < row.count; ++channel)
            addNode (nodes, row.channels[(std::size_t) channel].value,
                     name + (row.count == 1 ? " L/R" : channel == 0 ? " L" : " R"),
                     stripParam (slot, control, channel));
        addNode (nodes, row.link, name + " Link", stripLinkParam (slot, control));
    }
}

void StripPanel::focusAt (float x, float y)
{
    IAccessibleNodeList nodes;
    GetAccessibleNodes (nodes);
    for (int i = 1; i < (int) nodes.size(); ++i)
        if (nodes[(std::size_t) i].bounds.Contains (x, y))
        {
            GetUI()->SetKeyboardFocus (this, i, false);
            break;
        }
}

bool StripPanel::OnAccessibleAction (EAccessibleAction action, int nodeIdx, double)
{
    if (action != EAccessibleAction::Click || nodeIdx <= 0)
        return false;

    IAccessibleNodeList nodes;
    GetAccessibleNodes (nodes);
    if (nodeIdx >= (int) nodes.size())
        return false;

    const IRECT& bounds = nodes[(std::size_t) nodeIdx].bounds;
    OnMouseDown (bounds.MW(), bounds.MH(), IMouseMod {});
    return true;
}

void StripPanel::drawStrip (IGraphics& graphics, int slot)
{
    for (int control = 0; control < stripControls; ++control)
    {
        const StripRow row = stripRow (slot, control);
        for (int channel = 0; channel < row.count; ++channel)
        {
            const int param = stripParam (slot, control, channel);
            const char* suffix = row.count == 1 ? " L/R" : channel == 0 ? " L" : " R";
            const std::string name = std::string (stripName (control)) + suffix;
            drawKnob (graphics, row.channels[(std::size_t) channel], name.c_str(), false,
                      *GetDelegate()->GetParam (param));
        }

        graphics.FillRoundRect (row.linked ? kSyncOn : kFieldFill, row.link, 4.f);
        graphics.DrawText (IText (10.f, row.linked ? kText : kDimText).WithAlign (EAlign::Center),
                           row.linked ? "Linked" : "Split", row.link);
    }
}

StripPanel::StripTarget StripPanel::stripAt (int slot, float x, float y)
{
    for (int control = 0; control < stripControls; ++control)
    {
        const StripRow row = stripRow (slot, control);
        if (row.link.Contains (x, y))
            return { control, -1, {}, {} };

        for (int channel = 0; channel < row.count; ++channel)
        {
            const SlotRects& rects = row.channels[(std::size_t) channel];
            if (rects.value.Contains (x, y) || rects.knob.Contains (x, y) || rects.label.Contains (x, y))
                return { control, channel, rects.value, rects.knob };
        }
    }

    return {};
}

int StripPanel::partnerOf (int slot, const StripTarget& target)
{
    const int link = stripLinkParam (slot, target.control);
    return GetDelegate()->GetParam (link)->Bool() ? stripParam (slot, target.control, 1 - target.channel)
                                                  : -1;
}

void StripPanel::showMatchMenu (int slot, int control)
{
    menu.Clear();
    menu.AddItem ("Match L to R (change L)");
    menu.AddItem ("Match R to L (change R)");
    menu.SetFunction ([this, slot, control] (IPopupMenu* chosen) {
        const int destination = chosen != nullptr ? chosen->GetChosenItemIdx() : -1;
        if (destination != 0 && destination != 1)
            return;

        const int source = stripParam (slot, control, 1 - destination);
        const int target = stripParam (slot, control, destination);
        writeParam (target, GetDelegate()->GetParam (source)->GetNormalized());
    });
    GetUI()->CreatePopupMenu (*this, menu, stripRow (slot, control).link);
}

bool StripPanel::pressStrip (int slot, float x, float y, const IMouseMod& mod)
{
    editStripSlot = -1;
    const StripTarget target = stripAt (slot, x, y);
    if (target.control < 0)
        return false;

    if (target.channel < 0)
    {
        if (mod.R)
            showMatchMenu (slot, target.control);
        else
        {
            const int link = stripLinkParam (slot, target.control);
            writeParam (link, GetDelegate()->GetParam (link)->Bool() ? 0.0 : 1.0);
        }

        return true;
    }

    const int param = stripParam (slot, target.control, target.channel);
    if (target.value.Contains (x, y))
    {
        WDL_String display;
        GetDelegate()->GetParam (param)->GetDisplay (display);
        editStrip = target;
        editStripSlot = slot;
        GetUI()->CreateTextEntry (*this, kFieldText, target.value, display.Get(), kNoValIdx);
    }
    else if (target.knob.Contains (x, y))
        beginDrag (param, partnerOf (slot, target));

    return true;
}

bool StripPanel::resetStrip (int slot, float x, float y, int unit, int effect)
{
    const StripTarget target = stripAt (slot, x, y);
    if (target.channel < 0 || ! target.knob.Contains (x, y))
        return false;

    const int param = stripParam (slot, target.control, target.channel);
    const IParam* value = GetDelegate()->GetParam (param);
    double reset = value->GetDefault (true);
    if (slot != kBlockSlots)
    {
        const StereoStrip defaults = defaultStereoStrip (unit, effect);
        reset = value->ToNormalized (stripValue (defaults.channels[(std::size_t) target.channel],
                                                 target.control));
    }

    writeParam (param, reset, partnerOf (slot, target));
    return true;
}

bool StripPanel::finishStripEntry (int slot, const char* text)
{
    if (editStripSlot < 0)
        return false;

    if (slot == editStripSlot && text != nullptr)
    {
        const int param = stripParam (slot, editStrip.control, editStrip.channel);
        const IParam* value = GetDelegate()->GetParam (param);
        const double parsed = parseStrip (editStrip.control, text);
        if (std::isfinite (parsed))
            writeParam (param, value->ToNormalized (parsed), partnerOf (slot, editStrip));
    }

    editStripSlot = -1;
    return true;
}

int KnobPanel::slotAt (float x, float y, int rows) const
{
    const IRECT area = knobArea();
    if (! area.Contains (x, y))
        return -1;

    const float columnWidth = area.W() / (float) kKnobColumns;
    const float rowHeight = area.H() / (float) rows;
    const int column = std::clamp ((int) ((x - area.L) / columnWidth), 0, kKnobColumns - 1);
    const int row = std::clamp ((int) ((y - area.T) / rowHeight), 0, rows - 1);
    return row * kKnobColumns + column;
}

int KnobPanel::paramAt (const Block& selected, int index, const KnobDef*& knob) const
{
    knob = nullptr;
    if (! selected)
        return -1;

    const int knobIndex = selected.currentPage().knobAt (index);
    if (knobIndex < 0)
        return -1;

    knob = &selected.info->knobs[knobIndex];
    return blockKnobParam (selected.slot, knobIndex);
}

KnobPanel::SyncDraw KnobPanel::syncDrawOf (const Block& selected, int knobIndex)
{
    SyncDraw draw;
    draw.chip = "Sync";

    const SyncView view = handlers.syncView (selected.slot, knobIndex);
    if (view.note == 0)
        return draw;

    const KnobDef& knob = selected.info->knobs[knobIndex];
    draw.chip = syncNoteName (view.note);
    draw.clamped = view.clamped;
    if (! view.timed)
        return draw;

    const auto value = formatKnobValue (knob, view.raw, linkedRaw (selected, knob), true);
    draw.text = draw.chip + " " + value + (view.clamped ? " !" : "");
    return draw;
}

int KnobPanel::linkedRaw (const Block& selected, const KnobDef& knob)
{
    if (knob.link < 0)
        return 0;

    const IParam* linked = GetDelegate()->GetParam (blockKnobParam (selected.slot, knob.link));
    return linked != nullptr ? knobRaw (selected.info->knobs[knob.link], linked->GetNormalized()) : 0;
}

void StripPanel::writeParam (int param, double normalized, int partner)
{
    beginDrag (param, partner);
    sendValue (normalized);
    endDrag();
}

void KnobPanel::GetAccessibleNodes (IAccessibleNodeList& nodes)
{
    const Block selected = block();
    if (! selected)
        return;

    addNode (nodes, mRECT, selected.info->name);
    addNode (nodes, typeRect(), "Effect type");
    for (int page = 0; page < selected.layout.count; ++page)
        addNode (nodes, pageRect (page), selected.layout.pages[(std::size_t) page].name);

    for (int index = 0; index < kKnobSlots; ++index)
    {
        const KnobDef* knob = nullptr;
        const int param = paramAt (selected, index, knob);
        if (param < 0 || ! knob)
            continue;

        const auto rects = slotRects (index, rowCount (selected));
        addNode (nodes, knob->kind == RR_CHOICE ? rects.field : rects.value, knob->name, param);
        const int which = selected.currentPage().knobAt (index);
        if (syncKindOf (*selected.info, which) != SyncKind::None)
            addNode (nodes, rects.sync, std::string (knob->name) + " " + syncDrawOf (selected, which).chip);
    }
    addStripNodes (nodes, selected.slot);
    if (handlers.blockTempo && hasTempoControl (*selected.info))
        addNode (nodes, tempoRect(), "Block tempo");
}

void KnobPanel::Draw (IGraphics& graphics)
{
    graphics.FillRoundRect (kPanelFill, mRECT, 10.f);

    const Block selected = block();
    if (! selected)
    {
        graphics.DrawText (IText (13.f, kDimText).WithAlign (EAlign::Center),
                           "Select a block to edit its knobs", mRECT);
        return;
    }

    const IRECT tile = tileRect();
    graphics.FillRoundRect (kTileFill, tile, 8.f);

    // Without a family the unit is the block's identity, so it takes the title line instead.
    if (selected.info->family != nullptr)
        graphics.DrawText (IText (10.f, kDimText).WithAlign (EAlign::Center), getUnitName (selected.unit),
                           IRECT (tile.L + 6.f, tile.T + 8.f, tile.R - 6.f, tile.T + 26.f));

    graphics.DrawMultiLineText (IText (14.f, kText).WithAlign (EAlign::Center).WithVAlign (EVAlign::Middle),
                                selected.info->family != nullptr ? selected.info->family
                                                                 : getUnitName (selected.unit),
                                IRECT (tile.L + 6.f, tile.T + 24.f, tile.R - 6.f, typeRect().T - 4.f));
    drawFolder (graphics, typeRect(), selected.info->name);

    for (int page = 0; page < selected.layout.count; ++page)
    {
        const IRECT rect = pageRect (page);
        const bool current = page == selected.page;
        const char* name = selected.layout.pages[(std::size_t) page].name;

        graphics.FillRoundRect (current ? kPageCurrent : kPageFill, rect, 6.f);
        graphics.DrawText (IText (std::strlen (name) > 10 ? 10.f : 11.f, current ? kText : kDimText)
                               .WithAlign (EAlign::Near),
                           name, IRECT (rect.L + 7.f, rect.T, rect.R - 4.f, rect.B));
    }

    const int rows = rowCount (selected);
    for (int index = 0; index < kKnobSlots; ++index)
    {
        const KnobDef* knob = nullptr;
        const int param = paramAt (selected, index, knob);
        if (param < 0 || knob == nullptr)
            continue;

        const IParam* value = GetDelegate()->GetParam (param);
        if (value == nullptr)
            continue;

        const int knobIndex = selected.currentPage().knobAt (index);
        const bool syncable = syncKindOf (*selected.info, knobIndex) != SyncKind::None;
        SyncDraw sync = syncable ? syncDrawOf (selected, knobIndex) : SyncDraw {};

        // A tempo knob's box adds the time or rate its note really runs to its own text.
        if (sync.text.empty() && handlers.tempoReport)
        {
            const TempoReport report = handlers.tempoReport (selected.slot, knobIndex);
            if (report.shown && std::isfinite (report.value))
            {
                char number[32];
                formatNumber (number, sizeof (number), report.rate ? "%.2f Hz" : "%.1f ms",
                              report.value);

                WDL_String display;
                value->GetDisplay (display);
                sync.text = std::string (display.Get()) + " = " + number;
                sync.clamped = report.limited;
            }
        }

        drawKnob (graphics, slotRects (index, rows), knob->name, knob->kind == RR_CHOICE, *value,
                  sync.chip.empty() && sync.text.empty() ? nullptr : &sync);
    }

    graphics.FillRoundRect (kTileFill, stripArea(), 8.f);
    drawStrip (graphics, selected.slot);

    if (handlers.blockTempo && hasTempoControl (*selected.info))
    {
        const BlockTempo tempo = handlers.blockTempo (selected.slot);
        const std::string text = tempo.own ? "Own " + formatBpm (tempo.bpm) + " BPM" : "Follow";
        const IRECT rect = tempoRect();

        graphics.FillRoundRect (tempo.own ? kSyncOn : kFieldFill, rect, 3.f);
        graphics.DrawText (IText (9.f, tempo.own ? kText : kDimText).WithAlign (EAlign::Center), text.c_str(),
                           rect);
    }

    graphics.FillRoundRect (kTileFill, meterArea(), 8.f);
    if (handlers.meterView)
        for (const int side : { MeterBank::kIn, MeterBank::kOut })
            drawMeterColumn (graphics, meterRect (side), side == MeterBank::kIn ? "In" : "Out",
                             side == MeterBank::kIn ? handlers.meterView (selected.slot).in
                                                    : handlers.meterView (selected.slot).out,
                             selected.unit);
}

// Two bars, left and right, on the unit's scale: 0 dBFS marked, and the unit's least significant
// bit, below which the unit has no resolution left.
void StripPanel::drawMeterColumn (IGraphics& graphics, const IRECT& column, const char* name,
                                  const SideView& shown, int unit)
{
    const IRECT bars (column.L + 3.f, column.T + 28.f, column.L + 21.f, column.B - 24.f);
    const auto yOf = [&] (float db) { return bars.B - meterFraction (db, unit) * bars.H(); };

    for (int channel = 0; channel < 2; ++channel)
    {
        const PeakTrace& trace = shown.traces[(std::size_t) channel];
        const float left = bars.L + (float) channel * 10.f;
        const IRECT bar (left, bars.T, left + 8.f, bars.B);
        const IRECT lamp (bar.L, column.T + 8.f, bar.R, column.T + 20.f);
        graphics.FillRoundRect (shown.clips[(std::size_t) channel] ? kClip : kFieldFill, lamp, 2.f);
        graphics.DrawRoundRect (kFieldEdge, lamp, 2.f, nullptr, 1.f);
        graphics.FillRect (kFieldFill, bar);

        const float top = yOf (trace.levelDb);
        if (top < bars.B)
            graphics.FillRect (trace.levelDb >= 0.f ? kClip : kMeterFill,
                               IRECT (bar.L, top, bar.R, bar.B));

        if (trace.holdDb > kMeterSilenceDb)
            graphics.DrawLine (trace.holdDb >= 0.f ? kClip : kText, bar.L, yOf (trace.holdDb), bar.R,
                               yOf (trace.holdDb), nullptr, 1.5f);
    }

    const auto mark = [&] (float db, const IColor& color) {
        const float y = yOf (db);
        graphics.DrawLine (color, bars.L - 2.f, y, bars.R + 2.f, y, nullptr, 1.f);

        char text[16];
        formatNumber (text, sizeof (text), "%.0f", (double) db);
        graphics.DrawText (IText (8.f, color).WithAlign (EAlign::Near), text,
                           IRECT (bars.R + 3.f, y - 6.f, column.R, y + 6.f));
    };

    mark (0.0f, kDimText);
    if (unit != kMeterHost)
        mark (unitLsbDb (unit), kLsbMark);

    graphics.DrawText (IText (11.f, kDimText).WithAlign (EAlign::Center), name,
                       IRECT (column.L, column.B - 20.f, column.R, column.B - 4.f));
}

void StripPanel::drawKnob (IGraphics& graphics, const SlotRects& rects, const char* name, bool choice,
                           const IParam& param, const SyncDraw* sync)
{
    WDL_String display;
    param.GetDisplay (display);

    const bool following = sync != nullptr && ! sync->text.empty();
    const char* shown = following ? sync->text.c_str() : display.Get();

    if (choice)
    {
        drawFolder (graphics, rects.field, shown);
    }
    else
    {
        graphics.FillRoundRect (following && sync->clamped ? kSyncClamped : kFieldFill, rects.value, 4.f);
        graphics.DrawText (IText (std::strlen (shown) > 11 ? 9.f : 11.f, kText).WithAlign (EAlign::Center),
                           shown, rects.value);

        const float cx = rects.knob.MW();
        const float cy = rects.knob.MH();
        const float radius = rects.knob.W() * 0.5f - 2.f;
        const float angle = -135.f + 270.f * (float) param.GetNormalized();

        graphics.FillCircle (kKnobFill, cx, cy, radius);
        graphics.DrawCircle (kKnobEdge, cx, cy, radius, nullptr, 1.5f);
        graphics.DrawArc (following ? kDimText : kArc, cx, cy, radius - 3.5f, -135.f, angle, nullptr, 3.f);

        const float radians = angle * kPi / 180.f;
        graphics.DrawLine (kText, cx, cy, cx + std::sin (radians) * (radius - 8.f),
                           cy - std::cos (radians) * (radius - 8.f), nullptr, 2.f);
    }

    const IText label = IText (11.f, kDimText).WithAlign (EAlign::Center);
    IRECT measured = rects.label;
    const float width = graphics.MeasureText (label, name, measured);
    graphics.DrawText (width > rects.label.W() ? label.WithSize (11.f * rects.label.W() / width) : label,
                       name, rects.label);

    // A knob whose box only gains a reported value has no chip to draw.
    if (sync != nullptr && ! sync->chip.empty())
    {
        graphics.FillRoundRect (following ? (sync->clamped ? kSyncClamped : kSyncOn) : kFieldFill,
                                rects.sync, 3.f);
        graphics.DrawText (IText (9.f, following ? kText : kDimText).WithAlign (EAlign::Center),
                           sync->chip.c_str(), rects.sync);
    }
}

void StripPanel::drawFolder (IGraphics& graphics, const IRECT& bounds, const char* text)
{
    graphics.FillRoundRect (kFieldFill, bounds, 4.f);
    graphics.DrawRoundRect (kFieldEdge, bounds.GetPadded (-0.5f), 4.f, nullptr, 1.f);

    const float size = std::strlen (text) > 16 ? 10.f : 12.f;
    graphics.DrawText (IText (size, kText).WithAlign (EAlign::Center), text,
                       bounds.GetReducedFromRight (14.f));

    const float cx = bounds.R - 11.f;
    const float cy = bounds.MH();
    graphics.FillTriangle (kDimText, cx - 4.f, cy - 2.f, cx + 4.f, cy - 2.f, cx, cy + 3.f);
}

// The strip's tooltips: the panel is one control, so the text follows the pointer.
void KnobPanel::OnMouseOver (float x, float y, const IMouseMod& mod)
{
    IControl::OnMouseOver (x, y, mod);

    const Block selected = block();
    const StripTarget target = selected ? stripAt (selected.slot, x, y) : StripTarget {};
    if (target.control >= 0 && target.channel < 0)
        SetTooltip (kLinkTooltip);
    else
        SetTooltip (target.control == kStripTrim ? kTrimTooltip : "");
}

void KnobPanel::OnMouseDown (float x, float y, const IMouseMod& mod)
{
    const Block selected = block();
    if (! selected)
        return;

    focusAt (x, y);
    editSlot = -1;
    editTempoSlot = -1;
    if (pressStrip (selected.slot, x, y, mod))
        return;

    if (handlers.blockTempo && hasTempoControl (*selected.info) && tempoRect().Contains (x, y))
    {
        showTempoMenu (selected, tempoRect());
        return;
    }

    if (handlers.meterView)
    {
        for (const int side : { MeterBank::kIn, MeterBank::kOut })
        {
            if (meterRect (side).Contains (x, y))
            {
                handlers.clearMeter (selected.slot, side);
                return;
            }
        }
    }

    if (typeRect().Contains (x, y))
    {
        showTypeMenu (selected);
        return;
    }

    for (int page = 0; page < selected.layout.count; ++page)
    {
        if (pageRect (page).Contains (x, y))
        {
            handlers.setPage (page);
            SetDirty (false);
            return;
        }
    }

    const int index = slotAt (x, y, rowCount (selected));
    if (index < 0)
        return;

    const KnobDef* knob = nullptr;
    const int param = paramAt (selected, index, knob);
    if (param < 0 || knob == nullptr)
        return;

    const SlotRects rects = slotRects (index, rowCount (selected));
    const IParam* value = GetDelegate()->GetParam (param);
    if (value == nullptr)
        return;

    const int knobIndex = selected.currentPage().knobAt (index);
    if (rects.sync.Contains (x, y) && syncKindOf (*selected.info, knobIndex) != SyncKind::None)
    {
        showSyncMenu (selected, knobIndex, rects.sync);
        return;
    }

    if (knob->kind == RR_CHOICE)
    {
        if (rects.field.Contains (x, y))
            showChoiceMenu (param, *knob, rects.field);

        return;
    }

    if (rects.value.Contains (x, y))
    {
        WDL_String display;
        value->GetDisplay (display);
        editSlot = index;
        GetUI()->CreateTextEntry (*this, kFieldText, rects.value, display.Get(), kNoValIdx);
        return;
    }

    if (rects.knob.Contains (x, y))
        beginDrag (param);
}

void StripPanel::beginDrag (int param, int partner)
{
    const IParam* value = GetDelegate()->GetParam (param);
    if (value == nullptr)
        return;

    dragParam = param;
    dragValue = value->GetNormalized();
    dragPartner = partner;
    dragOffset = partner < 0 ? 0.0 : GetDelegate()->GetParam (partner)->GetNormalized() - dragValue;
    GetDelegate()->BeginInformHostOfParamChangeFromUI (param);
    if (partner >= 0)
        GetDelegate()->BeginInformHostOfParamChangeFromUI (partner);
}

void StripPanel::sendValue (double normalized)
{
    if (dragParam < 0)
        return;

    // Both channels have the same linear range. Stop the pair when either hits a limit.
    dragValue = std::clamp (normalized, std::max (0.0, -dragOffset), std::min (1.0, 1.0 - dragOffset));
    GetDelegate()->SendParameterValueFromUI (dragParam, dragValue);
    if (dragPartner >= 0)
        GetDelegate()->SendParameterValueFromUI (dragPartner, dragValue + dragOffset);

    SetDirty (false);
}

void StripPanel::OnMouseDrag (float, float, float dX, float dY, const IMouseMod&)
{
    sendValue (dragValue + ((double) dX - (double) dY) / 240.0);
}

void StripPanel::endDrag()
{
    if (dragParam < 0)
        return;

    if (dragPartner >= 0)
        GetDelegate()->EndInformHostOfParamChangeFromUI (dragPartner);
    GetDelegate()->EndInformHostOfParamChangeFromUI (dragParam);
    dragParam = -1;
    dragPartner = -1;
}

void StripPanel::OnMouseUp (float, float, const IMouseMod&)
{
    endDrag();
}

void KnobPanel::OnMouseDblClick (float x, float y, const IMouseMod&)
{
    const Block selected = block();
    if (! selected)
        return;

    if (resetStrip (selected.slot, x, y, selected.unit, selected.effect))
        return;

    const int index = slotAt (x, y, rowCount (selected));
    if (index < 0)
        return;

    const KnobDef* knob = nullptr;
    const int param = paramAt (selected, index, knob);
    const IParam* value = param >= 0 ? GetDelegate()->GetParam (param) : nullptr;

    if (value == nullptr || knob == nullptr || knob->kind == RR_CHOICE)
        return;

    // The slot's parameter default is the same for every effect, so reset comes from the knob.
    if (slotRects (index, rowCount (selected)).knob.Contains (x, y))
        writeParam (param, knobNormalized (*knob, knob->def));
}

void KnobPanel::OnTextEntryCompletion (const char* text, int)
{
    const Block selected = block();

    if (selected && editTempoSlot >= 0)
    {
        const int slot = editTempoSlot;
        editTempoSlot = -1;

        const double bpm = parseField (text, "BPM");
        if (slot == selected.slot && std::isfinite (bpm))
            handlers.setBlockTempo (slot, BlockTempo { true, bpm });

        SetDirty (false);
        return;
    }

    if (finishStripEntry (selected.slot, text) || ! selected || editSlot < 0)
        return;

    const KnobDef* knob = nullptr;
    const int param = paramAt (selected, editSlot, knob);
    const int editedIndex = editSlot;
    editSlot = -1;
    if (param < 0 || knob == nullptr)
        return;

    // A note value typed into a knob that can follow one sets the note instead of the value.
    const int knobIndex = selected.currentPage().knobAt (editedIndex);
    const int note = parseSyncNote (text);
    const bool synced = handlers.syncView (selected.slot, knobIndex).note != 0;
    if (syncKindOf (*selected.info, knobIndex) != SyncKind::None && note >= (synced ? 0 : 1))
    {
        handlers.setSyncNote (selected.slot, knobIndex, note);
        SetDirty (false);
        return;
    }

    writeParam (param, knobNormalized (*knob, parseKnobValue (*knob, text, linkedRaw (selected, *knob))));
}

void KnobPanel::showTypeMenu (const Block& selected)
{
    menu.Clear();
    menu.SetFunction ([this] (IPopupMenu* chosen) {
        const IPopupMenu::Item* item = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        const int cell = handlers.selected();
        if (item == nullptr || item->GetTag() < 0 || cell < 0)
            return;

        ChainGraph next = handlers.graph();
        if (next.setEffect (cell, effectTagUnit (item->GetTag()), effectTagEffect (item->GetTag())))
            handlers.commit (next);
    });

    fillEffectMenu (menu, selected.unit, selected.effect);
    GetUI()->CreatePopupMenu (*this, menu, typeRect());
}

void KnobPanel::showSyncMenu (const Block& selected, int knobIndex, const IRECT& bounds)
{
    const int slot = selected.slot;
    const int current = handlers.syncView (slot, knobIndex).note;

    menu.Clear();
    menu.SetFunction ([this, slot, knobIndex] (IPopupMenu* chosen) {
        const IPopupMenu::Item* item = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        if (item == nullptr || item->GetTag() < 0)
            return;

        handlers.setSyncNote (slot, knobIndex, item->GetTag());
        SetDirty (false);
    });

    menu.AddItem (new IPopupMenu::Item ("Off", current == 0 ? IPopupMenu::Item::kChecked
                                                            : IPopupMenu::Item::kNoFlags, 0));
    menu.AddItem (new IPopupMenu::Item (nullptr, IPopupMenu::Item::kSeparator));

    static const char* const kForms[] = { "Straight", "Dotted", "Triplet" };
    for (int form = 0; form < 3; ++form)
    {
        IPopupMenu* forms = new IPopupMenu();
        menu.AddItem (kForms[form], forms);

        for (int note = 1 + form; note <= kSyncNotes; note += 3)
            forms->AddItem (new IPopupMenu::Item (syncNoteName (note),
                                                  note == current ? IPopupMenu::Item::kChecked
                                                                  : IPopupMenu::Item::kNoFlags,
                                                  note));
    }

    GetUI()->CreatePopupMenu (*this, menu, bounds);
}

void KnobPanel::showTempoMenu (const Block& selected, const IRECT& bounds)
{
    const int slot = selected.slot;
    const BlockTempo tempo = handlers.blockTempo (slot);

    menu.Clear();
    menu.SetFunction ([this, slot, selected, bounds] (IPopupMenu* chosen) {
        const IPopupMenu::Item* item = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        if (item == nullptr || item->GetTag() < 0)
            return;

        if (item->GetTag() == 0)
            handlers.setBlockTempo (slot, BlockTempo {});
        else
            editTempo (selected, bounds);

        SetDirty (false);
    });

    menu.AddItem (new IPopupMenu::Item ("Follow", tempo.own ? IPopupMenu::Item::kNoFlags
                                                           : IPopupMenu::Item::kChecked, 0));
    menu.AddItem (new IPopupMenu::Item ("Own BPM", tempo.own ? IPopupMenu::Item::kChecked
                                                              : IPopupMenu::Item::kNoFlags, 1));

    GetUI()->CreatePopupMenu (*this, menu, bounds);
}

// A typed BPM starts from the block's own, or from the tempo it follows until it has one.
void KnobPanel::editTempo (const Block& selected, const IRECT& bounds)
{
    const BlockTempo tempo = handlers.blockTempo (selected.slot);
    const double shown = tempo.own ? tempo.bpm : handlers.rackTempo ? handlers.rackTempo() : tempo.bpm;
    const std::string text = formatBpm (shown);

    editSlot = -1;
    editTempoSlot = selected.slot;
    GetUI()->CreateTextEntry (*this, kFieldText,
                              IRECT (bounds.L - 24.f, bounds.T - 2.f, bounds.R + 24.f, bounds.B + 2.f),
                              text.c_str(), kNoValIdx);
}

void KnobPanel::showChoiceMenu (int param, const KnobDef& knob, const IRECT& bounds)
{
    const IParam* value = GetDelegate()->GetParam (param);
    if (value == nullptr || knob.choices == nullptr || knob.choices->count < 2)
        return;

    const int current = knobRaw (knob, value->GetNormalized()) - knob.min;
    const int count = knob.choices->count;

    menu.Clear();
    menu.SetFunction ([this, param, count] (IPopupMenu* chosen) {
        const IPopupMenu::Item* item = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        if (item == nullptr || item->GetTag() < 0)
            return;

        writeParam (param, (double) item->GetTag() / (double) (count - 1));
    });

    for (int choice = 0; choice < count; ++choice)
        menu.AddItem (new IPopupMenu::Item (knob.choices->items[choice],
                                            choice == current ? IPopupMenu::Item::kChecked
                                                              : IPopupMenu::Item::kNoFlags,
                                            choice));

    GetUI()->CreatePopupMenu (*this, menu, bounds);
}
