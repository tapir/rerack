#include "ChainGridControl.h"

#include "ChainEditor.h"
#include "ParamLayout.h"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace iplug;
using namespace igraphics;
using namespace chainui;

namespace
{
const IColor kCellFill (255, 33, 37, 42);
const IColor kCellEdge (255, 45, 51, 58);
const IColor kInputFill (255, 44, 104, 176);
const IColor kOutputFill (255, 46, 138, 88);
const IColor kTileText (255, 240, 243, 246);
const IColor kSelect (255, 238, 196, 62);
const IColor kCable (215, 176, 184, 194);
const IColor kCableDrag (255, 238, 196, 62);
// A backward cable crosses rows, so it runs over them in its own colour.
const IColor kBackwardCable (215, 214, 160, 226);
const IColor kBadgeFill (212, 16, 18, 22);
const IColor kDryText (255, 189, 226, 242);
const IColor kLevelTrack (170, 16, 18, 22);
const IColor kLevelFill (255, 112, 210, 150);
const IColor kClipFill (255, 226, 52, 52);

constexpr float kCorner = 8.f;
constexpr float kGap = 6.f;
constexpr float kHitDistance = 7.f;
constexpr int kCableTag = 1 << 20; // a cable entry in a cell menu, above every effect tag
constexpr int kDeleteTag = -1;
constexpr int kBypassTag = -2;
constexpr WireMask kToLeft = kWireLL | kWireRL;
constexpr WireMask kToRight = kWireLR | kWireRR;

constexpr int kChannelsTag = -3;
enum PatchButton { kPair, kSwap, kClear, kCancel, kApply, kButtons };
constexpr const char* kButtonNames[] = { "Stereo", "Swap", "Clear", "Cancel", "Apply" };

struct PatchLayout
{
    explicit PatchLayout (const IRECT& area) : panel (area.GetCentredInside (660.f, 250.f)) {}

    bool mono = false;

    IRECT pin (bool source, int channel) const
    {
        const float x = source ? panel.L + 26.f : panel.R - 186.f;
        if (! source && mono)
        {
            const float top = panel.T + (channel == 0 ? 53.f : channel == 1 ? 121.f : 87.f);
            return { x, top, x + 160.f, top + 28.f };
        }
        const float y = panel.T + 61.f + 46.f * static_cast<float> (channel);
        return { x, y, x + 160.f, y + 36.f };
    }

    IRECT button (int i) const
    {
        const float x = panel.L + 26.f + 100.f * static_cast<float> (i) + (i >= kCancel ? 116.f : 0.f);
        return { x, panel.B - 46.f, x + 92.f, panel.B - 14.f };
    }

    int hit (bool source, float x, float y) const
    {
        for (int i = 0; i < (! source && mono ? 3 : 2); ++i)
            if (pin (source, i).Contains (x, y))
                return i;
        return -1;
    }

    IRECT panel;
};

std::string cellTitle (const ChainGraph& graph, int cell)
{
    std::string title = cellName (cell);
    if (isFixedCell (cell))
        return title + (isSourceCell (cell) ? " In" : " Out");
    if (graph.hasEffect (cell))
    {
        const auto& block = graph.cells[static_cast<std::size_t> (cell)];
        title += " ";
        title += getEffectInfo (block.unit, block.effect).name;
    }
    return title;
}

std::string routeLabel (WireMask mask)
{
    if (mask == kWireStereo)
        return "Stereo";
    if (mask == (kWireLR | kWireRL))
        return "Swap";

    std::string label;
    for (int src = 0; src < 2; ++src)
    {
        const bool left = mask & wireBit (src, 0);
        const bool right = mask & wireBit (src, 1);
        if (! left && ! right)
            continue;
        if (! label.empty())
            label += " ";
        label += src == 0 ? "L>" : "R>";
        label += left && right ? "LR" : left ? "L" : "R";
    }
    return label;
}

std::string inputPin (const rr_channels* info, int channel)
{
    const std::string pin = channel == 0 ? "L" : "R";
    if (! info)
        return pin;
    const char* role = channelRole (channel == 0 ? info->left : info->right, channel);
    return pin == role ? pin : pin + " (" + role + ")";
}

WireMask incomingWires (const ChainGraph& graph, int cell)
{
    WireMask wires = 0;
    for (int from = 0; from < kGridCells; ++from)
        wires |= graph.route (from, cell);
    return wires;
}

std::string inputStatus (const rr_channels* wet, WireMask wires)
{
    const auto status = [wet] (int pin, bool wired) {
        return wired ? inputPin (wet, pin) + " wired" : inputPin (nullptr, pin) + " unwired";
    };
    return status (0, wires & kToLeft) + ", " + status (1, wires & kToRight);
}

IText tileText (const EffectInfo& info)
{
    const std::size_t length = std::strlen (info.name);
    const float size = length > 20 ? 9.f : length > 12 ? 10.f : 12.f;
    return IText (size, kTileText).WithAlign (EAlign::Center).WithVAlign (EVAlign::Middle);
}

bool isBackward (int from, int to)
{
    return cellCol (to) <= cellCol (from);
}

CableShape shapeBetween (const IRECT& from, const IRECT& to, bool backward)
{
    CableShape shape;

    if (backward)
    {
        // A backward cable leaves and returns under the row so it stays apart from a forward one.
        const float dip = std::clamp (18.f + std::abs (to.MW() - from.MW()) * 0.05f, 18.f, 34.f);
        shape.x1 = from.MW();
        shape.y1 = from.B;
        shape.c1x = from.MW();
        shape.c1y = from.B + dip;
        shape.c2x = to.MW();
        shape.c2y = to.B + dip;
        shape.x2 = to.MW();
        shape.y2 = to.B;
        return shape;
    }

    const float bend = std::clamp (std::abs (to.L - from.R) * 0.5f, 12.f, 120.f);
    shape.x1 = from.R;
    shape.y1 = from.MH();
    shape.c1x = from.R + bend;
    shape.c1y = from.MH();
    shape.c2x = to.L - bend;
    shape.c2y = to.MH();
    shape.x2 = to.L;
    shape.y2 = to.MH();
    return shape;
}

void pointOn (const CableShape& shape, float t, float& x, float& y)
{
    const float u = 1.f - t;
    x = u * u * u * shape.x1 + 3.f * u * u * t * shape.c1x + 3.f * u * t * t * shape.c2x
        + t * t * t * shape.x2;
    y = u * u * u * shape.y1 + 3.f * u * u * t * shape.c1y + 3.f * u * t * t * shape.c2y
        + t * t * t * shape.y2;
}

float distanceToSegment (float x, float y, float x1, float y1, float x2, float y2)
{
    const float dx = x2 - x1;
    const float dy = y2 - y1;
    const float length = dx * dx + dy * dy;
    const float t = length > 0.f ? std::clamp (((x - x1) * dx + (y - y1) * dy) / length, 0.f, 1.f) : 0.f;
    const float px = x1 + t * dx - x;
    const float py = y1 + t * dy - y;
    return std::sqrt (px * px + py * py);
}

float distanceToCable (const CableShape& shape, float x, float y)
{
    constexpr int kSteps = 24;
    float nearest = distanceToSegment (x, y, shape.x1, shape.y1, shape.x1, shape.y1);
    float px = shape.x1;
    float py = shape.y1;

    for (int step = 1; step <= kSteps; ++step)
    {
        float qx = 0.f;
        float qy = 0.f;
        pointOn (shape, (float) step / (float) kSteps, qx, qy);
        nearest = std::min (nearest, distanceToSegment (x, y, px, py, qx, qy));
        px = qx;
        py = qy;
    }

    return nearest;
}
} // namespace

ChainGridControl::ChainGridControl (const IRECT& bounds, Handlers callbacks)
: IControl (bounds), handlers (std::move (callbacks))
{
}

IRECT ChainGridControl::clipMarkerRect (int cell) const
{
    const IRECT rect = cellRect (cell);
    return IRECT (rect.R - 15.f, rect.T + 5.f, rect.R - 5.f, rect.T + 15.f);
}

bool ChainGridControl::clipped (int cell) const
{
    const ChainGraph& graph = handlers.graph();
    if (! graph.hasEffect (cell) || ! handlers.meterView)
        return false;

    const BlockView& view = handlers.meterView (graph.cells[(std::size_t) cell].slot);
    return view.in.clipped || view.out.clipped;
}

IRECT ChainGridControl::cellRect (int cell) const
{
    const float width = (mRECT.W() - (float) (kGridCols - 1) * kGap) / (float) kGridCols;
    const float height = (mRECT.H() - (float) (kGridRows - 1) * kGap) / (float) kGridRows;
    const float left = mRECT.L + (float) cellCol (cell) * (width + kGap);
    const float top = mRECT.T + (float) cellRow (cell) * (height + kGap);
    return IRECT (left, top, left + width, top + height);
}

int ChainGridControl::cellAt (float x, float y) const
{
    const float width = (mRECT.W() - (float) (kGridCols - 1) * kGap) / (float) kGridCols;
    const float height = (mRECT.H() - (float) (kGridRows - 1) * kGap) / (float) kGridRows;
    const int col = (int) std::floor ((x - mRECT.L) / (width + kGap));
    const int row = (int) std::floor ((y - mRECT.T) / (height + kGap));

    if (col < 0 || col >= kGridCols || row < 0 || row >= kGridRows)
        return -1;

    const float left = mRECT.L + (float) col * (width + kGap);
    const float top = mRECT.T + (float) row * (height + kGap);
    if (x > left + width || y > top + height)
        return -1;

    return cellIndex (row, col);
}

CableShape ChainGridControl::cableShape (int from, int to) const
{
    return shapeBetween (cellRect (from), cellRect (to), isBackward (from, to));
}

void ChainGridControl::Draw (IGraphics& graphics)
{
    const ChainGraph& graph = handlers.graph();
    if (patch.from >= 0)
    {
        drawPatch (graphics);
        if (patch.from >= 0)
            return;
    }

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        const IRECT rect = cellRect (cell);
        graphics.FillRoundRect (kCellFill, rect, kCorner);
        graphics.DrawRoundRect (kCellEdge, rect.GetPadded (-0.5f), kCorner, nullptr, 1.f);
    }

    const auto drawBundle = [&] (int from, int to, const IColor& color) {
        const auto mask = graph.route (from, to);
        const auto shape = cableShape (from, to);
        if (mask == kWireStereo)
        {
            drawCable (graphics, shape, color);
            return;
        }

        for (int src = 0; src < 2; ++src)
            for (int dest = 0; dest < 2; ++dest)
            {
                if (! (mask & wireBit (src, dest)))
                    continue;
                auto pin = shape;
                const float start = src ? 4.f : -4.f;
                const float end = dest ? 4.f : -4.f;
                if (isBackward (from, to))
                {
                    pin.x1 += start;
                    pin.x2 += end;
                }
                else
                {
                    pin.y1 += start;
                    pin.y2 += end;
                }
                pin.c1y += start;
                pin.c2y += end;
                drawCable (graphics, pin, src ? kLevelFill : kDryText);
            }
    };

    // A forward cable runs under the tiles; a backward one crosses rows, so it runs over them.
    for (int from = 0; from < kGridCells; ++from)
    {
        for (int to = 0; to < kGridCells; ++to)
        {
            if (! graph.connected (from, to) || isBackward (from, to))
                continue;

            drawBundle (from, to, kCable);
        }
    }

    std::array<int, kGridCells> order {};
    const auto live = graph.validateAndOrder (order) ? graph.liveRoutes (order) : WireTable {};
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        const auto& outputs = live[static_cast<std::size_t> (cell)];
        drawCell (graphics, graph, cell, std::any_of (outputs.begin(), outputs.end(),
                                                     [] (WireMask mask) { return mask != 0; }));
    }

    for (int from = 0; from < kGridCells; ++from)
    {
        for (int to = 0; to < kGridCells; ++to)
        {
            if (! graph.connected (from, to) || ! isBackward (from, to))
                continue;

            drawBundle (from, to, kBackwardCable);
        }
    }

    for (int from = 0; from < kGridCells; ++from)
    {
        for (int to = 0; to < kGridCells; ++to)
        {
            const WireMask mask = graph.route (from, to);
            if (! mask || mask == kWireStereo)
                continue;
            const IRECT tag = routeLabelRect (from, to);
            graphics.FillRoundRect (kBadgeFill, tag, 3.f);
            graphics.DrawText (IText (11.f, kSelect), routeLabel (mask).c_str(), tag);
        }
    }

    if (dragging && dragSource >= 0)
    {
        const int target = cellAt (dragX, dragY);
        const bool backward = target >= 0 && isBackward (dragSource, target);
        drawCable (graphics,
                   shapeBetween (cellRect (dragSource), IRECT (dragX, dragY, dragX, dragY), backward),
                   kCableDrag);
        if (target >= 0 && target != dragSource)
        {
            const char* problem = graph.cableProblem (dragSource, target);
            const auto mask = graph.route (dragSource, target);
            const std::string action = problem ? problem : choosePins ? "Choose channels"
                                       : mask ? "Disconnect: " + routeLabel (mask) : "Connect: L > L, R > R";
            const IRECT area = mRECT.GetCentredInside (290.f, 26.f)
                                    .GetTranslated (0.f, dragY < mRECT.MH() ? 94.f : -94.f);
            graphics.FillRoundRect (kCellFill, area, kCorner);
            graphics.DrawText (IText (14.f, kSelect), action.c_str(), area);
        }
    }
}

void ChainGridControl::openPatch (int from, int to)
{
    const auto& graph = handlers.graph();
    if (const char* problem = graph.cableProblem (from, to))
    {
        reportProblem (from, to, problem);
        return;
    }
    patch = { from, to, graph.route (from, to), graph };
    GetUI()->SetModalControl (this);
    GetUI()->SetKeyboardFocus (this, kPair, false);
    SetDirty (false);
}

void ChainGridControl::drawPatch (IGraphics& graphics)
{
    if (handlers.graph() != patch.graph)
    {
        GetUI()->SetModalControl (nullptr);
        GetUI()->SetKeyboardFocus (this, patch.from + 1, false);
        patch.from = -1;
        return;
    }
    PatchLayout layout (mRECT);
    const auto& panel = layout.panel;
    const auto* wet = handlers.wetChannels ? handlers.wetChannels (patch.to) : nullptr;
    const bool bypass = patch.graph.cells[(std::size_t) patch.to].bypass;
    layout.mono = patch.mono = wet && wet->input == RR_IN_AVERAGE && ! bypass;
    graphics.FillRect (IColor (255, 13, 16, 20), mRECT);
    graphics.FillRoundRect (kCellFill, panel, kCorner);
    graphics.DrawRoundRect (kCellEdge, panel, kCorner);
    const auto line = [&] (float y, const std::string& text, const IColor& color) {
        const IRECT area (panel.L + 12.f, panel.T + y, panel.R - 12.f, panel.T + y + 20.f);
        graphics.DrawText (IText (14.f, color), text.c_str(), area);
    };
    line (9.f, cellTitle (patch.graph, patch.from) + "   >   " + cellTitle (patch.graph, patch.to), kTileText);
    line (31.f, "Drag from an output to an input to add or remove a wire.", kDryText);

    int counts[2] {};
    for (int i = 0; i < kGridCells; ++i)
    {
        const WireMask mask = i == patch.from ? patch.mask : patch.graph.route (i, patch.to);
        for (int src = 0; src < 2; ++src)
            for (int dest = 0; dest < 2; ++dest)
                counts[dest] += (mask & wireBit (src, dest)) != 0;
    }
    const int hover = layout.hit (false, dragX, dragY);
    if (patch.mono)
    {
        const IRECT both = layout.pin (false, 2);
        const bool active = patch.source >= 0 && hover == 2;
        graphics.FillRoundRect (active ? kSelect : kOutputFill, both, kCorner);
        graphics.DrawText (IText (14.f, active ? kCellFill : kTileText), "Mono: feed both", both);
    }
    for (int ch = 0; ch < 2; ++ch)
    {
        const IRECT out = layout.pin (true, ch);
        const IRECT in = layout.pin (false, ch);
        const bool active = patch.source >= 0 && hover == ch;
        const std::string label = inputPin (bypass ? nullptr : wet, ch)
                                  + (counts[ch] > 1 ? "   + Sum" : counts[ch] ? "" : "   Unwired");
        graphics.FillRoundRect (patch.source == ch ? kSelect : kInputFill, out, kCorner);
        graphics.FillRoundRect (active ? kSelect : kOutputFill, in, kCorner);
        graphics.DrawText (IText (15.f, patch.source == ch ? kCellFill : kTileText),
                           ch == 0 ? "L output" : "R output", out);
        graphics.DrawText (IText (15.f, active ? kCellFill : kTileText), label.c_str(), in);
        for (int dest = 0; dest < 2; ++dest)
            if (patch.mask & wireBit (ch, dest))
                drawCable (graphics, shapeBetween (out, layout.pin (false, dest), false),
                           ch == 0 ? kDryText : kLevelFill);
    }

    std::string hint = bypass ? "Bypass: the two lanes pass straight through."
                              : wet && wet->detail ? wet->detail : "Each input sums its wires at unity.";
    if (patch.source >= 0)
    {
        drawCable (graphics, shapeBetween (layout.pin (true, patch.source),
                                           IRECT (dragX, dragY, dragX, dragY), false), kCableDrag);
        if (hover >= 0)
        {
            const auto pins = patch.pins (hover);
            hint = std::string ((patch.mask & pins) == pins ? "Remove " : "Connect ") + routeLabel (pins);
            if (wet && ! bypass)
                hint += hover == 2 ? "   |   This also changes both dry feeds."
                                   : "   |   Also changes the " + std::string (hover ? "right" : "left") + " dry feed.";
        }
    }
    line (151.f, hint, kDryText);
    const std::string summary = patch.mask ? routeLabel (patch.mask) : "No wires";
    line (174.f, summary + "    |    " + (counts[0] > 1 || counts[1] > 1
                                          ? "Multiple wires on one pin sum at unity."
                                          : "Changes are silent until Apply."), kSelect);
    for (int i = 0; i < kButtons; ++i)
    {
        const IRECT button = layout.button (i);
        graphics.FillRoundRect (i == kApply ? kInputFill : kCellEdge, button, 5.f);
        graphics.DrawText (IText (14.f, kTileText), kButtonNames[i], button);
    }
}

void ChainGridControl::pressPatch (float x, float y)
{
    const PatchLayout layout (mRECT);
    const int origin = patch.from;
    if (! layout.panel.Contains (x, y) || patch.graph != handlers.graph())
        patch.from = -1;
    else if (layout.button (kApply).Contains (x, y))
    {
        const int from = patch.from;
        patch.from = -1;
        setRoute (from, patch.to, patch.mask);
    }
    else if (layout.button (kCancel).Contains (x, y))
        patch.from = -1;
    else if (layout.button (kPair).Contains (x, y))
        patch.mask = kWireStereo;
    else if (layout.button (kSwap).Contains (x, y))
        patch.mask = kWireLR | kWireRL;
    else if (layout.button (kClear).Contains (x, y))
        patch.mask = 0;
    else
    {
        patch.source = layout.hit (true, x, y);
        dragX = x;
        dragY = y;
    }
    if (patch.from < 0)
    {
        GetUI()->SetModalControl (nullptr);
        GetUI()->SetKeyboardFocus (this, origin + 1, false);
    }
    SetDirty (false);
}

bool ChainGridControl::OnKeyDown (float, float, const IKeyPress& key)
{
    // iPlug restores the old node after Click, but closing the patch changes the node list.
    if (patch.from >= 0 && (key.VK == kVK_RETURN || key.VK == kVK_SPACE))
    {
        int node = -1;
        if (GetUI()->GetKeyboardFocus (&node) == this && (node == kCancel || node == kApply))
        {
            const int origin = patch.from;
            OnAccessibleAction (EAccessibleAction::Click, node, 0.0);
            GetUI()->SetKeyboardFocus (this, origin + 1);
            return true;
        }
    }
    if (key.VK != kVK_ESCAPE || (patch.from < 0 && dragSource < 0))
        return false;
    const int origin = patch.from >= 0 ? patch.from : dragSource;
    if (patch.from >= 0)
        GetUI()->SetModalControl (nullptr);
    patch.from = dragSource = -1;
    GetUI()->SetKeyboardFocus (this, origin + 1, false);
    dragging = false;
    SetDirty (false);
    return true;
}

void ChainGridControl::drawCell (IGraphics& graphics, const ChainGraph& graph, int cell, bool live) const
{
    const IRECT rect = cellRect (cell);

    if (graph.occupied (cell))
    {
        if (isFixedCell (cell))
        {
            graphics.FillRoundRect (cell == kInputCell ? kInputFill : kOutputFill, rect, kCorner);
            graphics.DrawText (IText (13.f, kTileText), cell == kInputCell ? "In" : "Out",
                               rect.GetTranslated (0.f, -6.f));
            graphics.DrawText (IText (10.f, kTileText), "L / R", rect.GetTranslated (0.f, 9.f));
        }
        else
        {
            const GridBlock& block = graph.cells[(std::size_t) cell];
            const EffectInfo& info = getEffectInfo (block.unit, block.effect);
            // Off the signal path the block is silent; a bypassed one still passes its input along.
            float alpha = live ? 1.f : 0.35f;
            if (block.bypass)
                alpha = std::min (alpha, 0.5f);

            graphics.FillRoundRect (familyColor (info).WithOpacity (alpha), rect, kCorner);
            const bool clip = clipped (cell);
            const IRECT title (rect.L + 4.f, rect.T + 3.f, rect.R - (clip ? 16.f : 4.f), rect.B - 30.f);
            const auto name = tileText (info).WithFGColor (kTileText.WithOpacity (std::max (alpha, 0.75f)));
            // NanoVG centers multiline text half a line above the supplied midpoint.
            graphics.DrawMultiLineText (name, info.name, title.GetTranslated (0.f, name.mSize * 0.5f));

            const IRECT tag (rect.L + 4.f, rect.B - 29.f, rect.R - 4.f, rect.B - 16.f);
            const rr_channels* wet = handlers.wetChannels ? handlers.wetChannels (cell) : nullptr;
            if (wet)
            {
                const std::string badge = "WET " + channelBadge (*wet);
                const IText text (9.f, kTileText);
                IRECT measured;
                const float width = graphics.MeasureText (text, badge.c_str(), measured);
                const float scale = std::min (1.f, (tag.W() - 3.f) / std::max (width, 1.f));
                graphics.FillRoundRect (kBadgeFill, tag, 3.f);
                graphics.DrawText (text.WithSize (text.mSize * scale), badge.c_str(), tag);
            }

            const IRECT footer (tag.L, tag.B + 1.f, tag.R, rect.B - 3.f);
            graphics.FillRoundRect (kBadgeFill, footer, 3.f);
            if (block.bypass)
                graphics.DrawText (IText (9.f, kSelect), "BYPASS L/R", footer);
            else
            {
                const WireMask wires = incomingWires (graph, cell);
                const bool left = wires & kToLeft;
                const bool right = wires & kToRight;
                const bool dryLeft = left && wet && wet->left == RR_CH_UNUSED;
                const bool dryRight = right && wet && wet->right == RR_CH_UNUSED;
                const char* dry = "DRY L/R";
                if (! wires)
                    dry = "Unwired";
                else if (dryLeft != dryRight)
                    dry = dryLeft ? "L dry only" : "R dry only";
                else if (! left || ! right)
                    dry = left ? "DRY L/-" : "DRY -/R";
                const IColor& color = dryLeft || dryRight ? kSelect : kDryText;
                graphics.DrawText (IText (8.5f, color), dry, footer.GetFromLeft (39.f));
            }

            if (handlers.meterView && ! block.bypass)
            {
                const BlockView& view = handlers.meterView (block.slot);
                const float level = std::max (view.out.traces[0].levelDb, view.out.traces[1].levelDb);
                const IRECT track (footer.L + 40.f, footer.MH() - 2.f, footer.R - 3.f, footer.MH() + 2.f);
                graphics.FillRoundRect (kLevelTrack, track, 2.f);

                const float fraction = meterFraction (level, block.unit);
                if (fraction > 0.f)
                    graphics.FillRoundRect (level >= 0.f ? kClipFill : kLevelFill,
                                            track.FracRect (EDirection::Horizontal, fraction), 2.f);
            }
            if (clip)
                graphics.FillRoundRect (kClipFill, clipMarkerRect (cell), 3.f);
        }
    }

    if (cell == handlers.selected())
        graphics.DrawRoundRect (kSelect, rect.GetPadded (-1.5f), kCorner, nullptr, 2.5f);

    if (graph.occupied (cell))
        for (const bool output : { false, true })
        {
            if (output ? isSinkCell (cell) : isSourceCell (cell))
                continue;
            const auto port = socketRect (cell, output);
            graphics.FillRoundRect (kBadgeFill, port, 4.f);
            graphics.FillCircle (kDryText, port.MW(), port.MH() - 4.f, 2.f);
            graphics.FillCircle (kLevelFill, port.MW(), port.MH() + 4.f, 2.f);
        }
}

IRECT ChainGridControl::socketRect (int cell, bool output) const
{
    const IRECT rect = cellRect (cell);
    const float x = output ? rect.R - 4.f : rect.L + 4.f;
    return { x - 4.f, rect.MH() - 9.f, x + 4.f, rect.MH() + 9.f };
}

void ChainGridControl::openSocket (int cell, bool output)
{
    int peer = -1;
    const auto& graph = handlers.graph();
    for (int other = 0; other < kGridCells; ++other)
    {
        if (! (output ? graph.connected (cell, other) : graph.connected (other, cell)))
            continue;
        if (peer >= 0)
        {
            showCableListMenu (cell);
            return;
        }
        peer = other;
    }
    if (peer < 0)
        showCableListMenu (cell);
    else if (output)
        openPatch (cell, peer);
    else
        openPatch (peer, cell);
}

void ChainGridControl::drawCable (IGraphics& graphics, const CableShape& shape, const IColor& color) const
{
    IStrokeOptions options;
    options.mCapOption = ELineCap::Round;

    graphics.PathClear();
    graphics.PathMoveTo (shape.x1, shape.y1);
    graphics.PathCubicBezierTo (shape.c1x, shape.c1y, shape.c2x, shape.c2y, shape.x2, shape.y2);
    graphics.PathStroke (IPattern (color), 3.f, options);
}

IRECT ChainGridControl::routeLabelRect (int from, int to) const
{
    float x = 0.f;
    float y = 0.f;
    pointOn (cableShape (from, to), 0.5f, x, y);
    constexpr float half = 26.f;
    constexpr float edge = 7.f;
    const auto& graph = handlers.graph();
    if (graph.occupied (cellAt (x - half, y)) || graph.occupied (cellAt (x + half, y)))
    {
        const IRECT start = cellRect (from);
        if (! isBackward (from, to))
        {
            x = start.R + kGap / 2.f;
            y = start.T - kGap / 2.f;
        }
        else
        {
            x = start.MW();
            y = start.B + kGap / 2.f;
        }
    }
    x = std::clamp (x, mRECT.L + half, mRECT.R - half);
    y = std::clamp (y, mRECT.T + edge, mRECT.B - edge);
    return IRECT (x - half, y - edge, x + half, y + edge);
}

bool ChainGridControl::cableAt (float x, float y, int& from, int& to) const
{
    const ChainGraph& graph = handlers.graph();
    float nearest = kHitDistance;

    for (int source = 0; source < kGridCells; ++source)
    {
        for (int target = 0; target < kGridCells; ++target)
        {
            const WireMask mask = graph.route (source, target);
            if (! mask)
                continue;
            if (mask != kWireStereo && routeLabelRect (source, target).Contains (x, y))
            {
                from = source;
                to = target;
                return true;
            }

            const float distance = distanceToCable (cableShape (source, target), x, y);
            if (distance > nearest)
                continue;

            nearest = distance;
            from = source;
            to = target;
        }
    }

    return from >= 0;
}

IRECT ChainGridControl::cableEntryRect (int from, int to) const
{
    float x = 0.f;
    float y = 0.f;
    pointOn (cableShape (from, to), 0.5f, x, y);
    x = std::clamp (x, mRECT.L + 54.f, mRECT.R - 54.f);
    y = std::clamp (y, mRECT.T + 14.f, mRECT.B - 14.f);
    return IRECT (x - 54.f, y - 13.f, x + 54.f, y + 13.f);
}

bool ChainGridControl::hasCables (int cell) const
{
    const ChainGraph& graph = handlers.graph();
    for (int other = 0; other < kGridCells; ++other)
        if (graph.connected (cell, other) || graph.connected (other, cell))
            return true;

    return false;
}

void ChainGridControl::addCableItems (IPopupMenu& parent, int cell) const
{
    const ChainGraph& graph = handlers.graph();

    for (int to = 0; to < kGridCells; ++to)
    {
        if (! graph.connected (cell, to))
            continue;

        const std::string text = "To " + cellTitle (graph, to) + ": " + routeLabel (graph.route (cell, to));
        parent.AddItem (new IPopupMenu::Item (text.c_str(), IPopupMenu::Item::kNoFlags,
                                             kCableTag + cell * kGridCells + to));
    }

    for (int from = 0; from < kGridCells; ++from)
    {
        if (! graph.connected (from, cell))
            continue;

        const std::string text = "From " + cellTitle (graph, from) + ": " + routeLabel (graph.route (from, cell));
        parent.AddItem (new IPopupMenu::Item (text.c_str(), IPopupMenu::Item::kNoFlags,
                                             kCableTag + from * kGridCells + cell));
    }
}

void ChainGridControl::addRouteTargets (int cell)
{
    const ChainGraph& graph = handlers.graph();
    auto* targets = new IPopupMenu();
    menu.AddItem (isSinkCell (cell) ? "Route L/R from" : "Route L/R to", targets);
    for (int row = 0; row < kGridRows; ++row)
    {
        auto* choices = new IPopupMenu();
        const std::string title = std::string ("Row ") + static_cast<char> ('A' + row);
        targets->AddItem (title.c_str(), choices);
        for (int col = 0; col < kGridCols; ++col)
        {
            const int other = cellIndex (row, col);
            const int from = isSinkCell (cell) ? other : cell;
            const int to = isSinkCell (cell) ? cell : other;
            const int flags = ! graph.canConnect (from, to) ? IPopupMenu::Item::kDisabled
                              : graph.connected (from, to) ? IPopupMenu::Item::kChecked
                                                          : IPopupMenu::Item::kNoFlags;
            choices->AddItem (new IPopupMenu::Item (cellTitle (graph, other).c_str(), flags,
                                                    kCableTag + from * kGridCells + to));
        }
    }
}

void ChainGridControl::setRoute (int from, int to, WireMask mask)
{
    ChainGraph next = handlers.graph();
    if (next.route (from, to) == mask)
        return;
    if (! next.setRoute (from, to, mask))
    {
        reportProblem (from, to, next.cableProblem (from, to));
        return;
    }
    if (handlers.commit (next) && next.hasEffect (to))
        handlers.select (to);
}

std::string ChainGridControl::channelHint (int cell) const
{
    const auto& graph = handlers.graph();
    const auto* wet = handlers.wetChannels ? handlers.wetChannels (cell) : nullptr;
    if (! wet || ! graph.hasEffect (cell))
        return {};
    const auto feeds = incomingWires (graph, cell);
    const bool bypass = graph.cells[static_cast<std::size_t> (cell)].bypass;
    if (! bypass && feeds)
    {
        if (wet->input == RR_IN_LEFT && ! (feeds & kToLeft))
            return cellName (cell) + ": R feeds dry only. Route to L for wet audio.";
        if (wet->input == RR_IN_RIGHT && ! (feeds & kToRight))
            return cellName (cell) + ": L feeds dry only. Route to R for wet audio.";
    }
    const std::string prefix = bypass ? "Bypassed. Wet: " : "Wet: ";
    return prefix + (wet->detail ? wet->detail : channelBadge (*wet))
           + " Dry and bypass keep the wired channels separate.";
}

void ChainGridControl::reportProblem (int from, int to, const char* problem) const
{
    if (handlers.report == nullptr || problem == nullptr)
        return;

    handlers.report (cellName (from) + " to " + cellName (to) + ": " + problem);
}

std::string ChainGridControl::cellDescription (int cell) const
{
    const auto& graph = handlers.graph();
    if (isSourceCell (cell))
        return "Stereo L/R. Drag for stereo or Shift-drag to choose pins.";

    const bool effect = graph.hasEffect (cell);
    const rr_channels* wet = effect && handlers.wetChannels ? handlers.wetChannels (cell) : nullptr;
    std::string text = inputStatus (wet, incomingWires (graph, cell)) + ". ";
    if (! effect)
        return text + "Right-click to route L/R.";
    if (graph.cells[static_cast<std::size_t> (cell)].bypass)
        text += "Bypassed. ";
    if (wet)
    {
        text += "Wet: " + channelBadge (*wet) + ". ";
        if (wet->detail)
            text += wet->detail;
    }
    return text + " Dry and bypass keep L/R separate.";
}

void ChainGridControl::OnMouseOver (float x, float y, const IMouseMod& mod)
{
    IControl::OnMouseOver (x, y, mod);
    if (patch.from >= 0)
    {
        SetTooltip ("Drag a pin to toggle a wire. Apply commits the preview. Escape cancels.");
        return;
    }
    const int cell = cellAt (x, y);
    const auto& graph = handlers.graph();
    if (graph.occupied (cell))
    {
        const bool output = ! isSinkCell (cell) && socketRect (cell, true).Contains (x, y);
        const bool input = ! isSourceCell (cell) && socketRect (cell, false).Contains (x, y);
        SetTooltip (output ? "Click to inspect the output wires or drag to choose channels."
                           : input ? "Click to inspect the input wires." : cellDescription (cell).c_str());
        return;
    }
    int from = -1;
    int to = -1;
    if (cableAt (x, y, from, to))
    {
        const std::string text = cellTitle (graph, from) + " to " + cellTitle (graph, to) + ": "
                                 + routeLabel (graph.route (from, to)) + ". Right-click to edit L/R.";
        SetTooltip (text.c_str());
    }
    else
        SetTooltip ("Click to add an effect. Right-click for L/R routing.");
}

void ChainGridControl::GetAccessibleNodes (IAccessibleNodeList& nodes)
{
    if (patch.from >= 0)
    {
        const PatchLayout layout (mRECT);
        for (int i = 0; i < kButtons; ++i)
        {
            auto& button = nodes.emplace_back();
            button.bounds = layout.button (i);
            button.role = EAccessibleRole::Button;
            button.label.Set (kButtonNames[i]);
            button.focusable = true;
        }
        return;
    }
    auto& grid = nodes.emplace_back();
    grid.role = EAccessibleRole::Group;
    grid.bounds = mRECT;
    grid.label.Set ("Chain routing");
    const auto& graph = handlers.graph();
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        auto& node = nodes.emplace_back();
        node.role = EAccessibleRole::Button;
        node.bounds = cellRect (cell);
        node.label.Set ((cellTitle (graph, cell) + " routing").c_str());
        node.description.Set (cellDescription (cell).c_str());
        node.focusable = true;
    }
}

bool ChainGridControl::OnAccessibleAction (EAccessibleAction action, int nodeIdx, double)
{
    if (action != EAccessibleAction::Click)
        return false;
    if (patch.from >= 0 && nodeIdx >= 0 && nodeIdx < kButtons)
    {
        const auto button = PatchLayout (mRECT).button (nodeIdx);
        pressPatch (button.MW(), button.MH());
        return true;
    }
    if (patch.from >= 0 || nodeIdx < 1 || nodeIdx > kGridCells)
        return false;
    const int cell = nodeIdx - 1;
    if (handlers.graph().hasEffect (cell))
    {
        handlers.select (cell);
        showBlockMenu (cell);
    }
    else if (isFixedCell (cell))
    {
        handlers.select (cell);
        showCableListMenu (cell);
    }
    else
        showPlaceMenu (cell);
    return true;
}

void ChainGridControl::OnMouseDown (float x, float y, const IMouseMod& mod)
{
    const int cell = cellAt (x, y);
    const ChainGraph& graph = handlers.graph();
    dragging = false;
    dragSource = -1;

    if (patch.from >= 0)
    {
        pressPatch (x, y);
        return;
    }
    if (cell >= 0)
        GetUI()->SetKeyboardFocus (this, cell + 1, false);
    fromSocket = false;
    choosePins = mod.S;
    if (! mod.R && cell >= 0 && clipped (cell) && clipMarkerRect (cell).Contains (x, y))
    {
        const int slot = graph.cells[(std::size_t) cell].slot;
        handlers.clearMeter (slot, MeterBank::kIn);
        handlers.clearMeter (slot, MeterBank::kOut);
        return;
    }

    if (mod.R)
    {
        if (cell >= 0 && graph.hasEffect (cell))
        {
            handlers.select (cell);
            showBlockMenu (cell);
            return;
        }

        if (cell >= 0 && (isFixedCell (cell) || hasCables (cell)))
        {
            showCableListMenu (cell);
            return;
        }

        int from = -1;
        int to = -1;
        if (cableAt (x, y, from, to))
            showCableMenu (from, to);
        else if (cell >= 0)
            showCableListMenu (cell);

        return;
    }

    if (cell < 0)
    {
        handlers.select (-1);
        return;
    }

    if (graph.occupied (cell) && ! isSourceCell (cell) && socketRect (cell, false).Contains (x, y))
    {
        openSocket (cell, false);
        return;
    }
    if (isSinkCell (cell))
    {
        handlers.select (cell);
    }
    else if (mod.S || isSourceCell (cell) || graph.hasEffect (cell))
    {
        handlers.select (cell);
        fromSocket = graph.occupied (cell) && socketRect (cell, true).Contains (x, y);
        dragSource = cell;
        downX = x;
        downY = y;
        dragX = x;
        dragY = y;
    }
    else if (! graph.occupied (cell))
    {
        handlers.select (-1);
        showPlaceMenu (cell);
    }
}

void ChainGridControl::OnMouseDrag (float x, float y, float, float, const IMouseMod& mod)
{
    if (patch.from >= 0)
    {
        dragX = x;
        dragY = y;
        SetDirty (false);
        return;
    }
    choosePins = choosePins || fromSocket || mod.S;
    if (dragSource < 0)
        return;

    if (! dragging && std::abs (x - downX) + std::abs (y - downY) < 5.f)
        return;

    dragX = x;
    dragY = y;
    dragging = true;
    SetDirty (false);
}

void ChainGridControl::OnMouseUp (float x, float y, const IMouseMod& mod)
{
    if (patch.from >= 0 && patch.source >= 0)
    {
        PatchLayout layout (mRECT);
        layout.mono = patch.mono;
        const int dest = layout.hit (false, x, y);
        if (dest >= 0)
        {
            const auto pins = patch.pins (dest);
            if ((patch.mask & pins) == pins)
                patch.mask ^= pins;
            else
                patch.mask |= pins;
        }
        patch.source = -1;
        SetDirty (false);
        return;
    }

    if (! dragging && fromSocket && dragSource >= 0)
        openSocket (dragSource, true);
    if (dragging && dragSource >= 0)
    {
        const int target = cellAt (x, y);
        if (target >= 0 && target != dragSource)
        {
            if (choosePins || mod.S)
                openPatch (dragSource, target);
            else
                setRoute (dragSource, target, handlers.graph().connected (dragSource, target) ? 0 : kWireStereo);
        }
    }

    dragging = false;
    dragSource = -1;
    SetDirty (false);
}

void ChainGridControl::showPlaceMenu (int cell)
{
    menu.Clear();
    menu.SetFunction ([this, cell] (IPopupMenu* chosen) {
        const IPopupMenu::Item* item = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        if (item == nullptr || item->GetTag() < 0)
            return;

        ChainGraph next = handlers.graph();
        if (! next.insert (cell, effectTagUnit (item->GetTag()), effectTagEffect (item->GetTag())))
        {
            if (handlers.report != nullptr)
                handlers.report (next.freeSlot() < 0
                                     ? "the grid holds " + std::to_string (kBlockSlots) + " blocks"
                                     : cellName (cell) + ": insertion would join separate routes or close a loop");

            return;
        }

        if (handlers.commit (next))
            handlers.select (cell);
    });

    fillEffectMenu (menu, -1, -1);
    GetUI()->CreatePopupMenu (*this, menu, cellRect (cell));
}

void ChainGridControl::showBlockMenu (int cell)
{
    const ChainGraph& graph = handlers.graph();
    const GridBlock block = graph.cells[(std::size_t) cell];

    menu.Clear();
    menu.SetFunction ([this, cell] (IPopupMenu* chosen) {
        const IPopupMenu::Item* item = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        if (item == nullptr)
            return;

        const int tag = item->GetTag();
        ChainGraph next = handlers.graph();

        if (tag == kBypassTag)
        {
            if (next.setBypass (cell, ! next.cells[(std::size_t) cell].bypass))
                handlers.commit (next);

            return;
        }

        if (tag == kDeleteTag)
        {
            if (! next.remove (cell))
            {
                if (handlers.report != nullptr)
                    handlers.report (cellName (cell) + ": cannot remove this block");
            }
            else if (handlers.commit (next))
            {
                handlers.select (-1);
            }

            return;
        }

        if (tag >= kCableTag)
        {
            const int code = tag - kCableTag;
            showCableMenu (code / kGridCells, code % kGridCells);
            return;
        }

        if (tag >= 0 && next.setEffect (cell, effectTagUnit (tag), effectTagEffect (tag)))
            handlers.commit (next);
    });

    menu.AddItem (new IPopupMenu::Item ("Bypass", block.bypass ? IPopupMenu::Item::kChecked
                                                              : IPopupMenu::Item::kNoFlags,
                                        kBypassTag));

    IPopupMenu* change = new IPopupMenu();
    menu.AddItem ("Change Effect", change);
    fillEffectMenu (*change, block.unit, block.effect);

    if (hasCables (cell))
    {
        IPopupMenu* cables = new IPopupMenu();
        menu.AddItem ("Cables (L/R)", cables);
        addCableItems (*cables, cell);
    }

    menu.AddItem (new IPopupMenu::Item ("Delete", IPopupMenu::Item::kNoFlags, kDeleteTag));
    addRouteTargets (cell);

    GetUI()->CreatePopupMenu (*this, menu, cellRect (cell));
}

void ChainGridControl::showCableListMenu (int cell)
{
    menu.Clear();
    menu.SetFunction ([this] (IPopupMenu* chosen) {
        const IPopupMenu::Item* item = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        if (item == nullptr || item->GetTag() < kCableTag)
            return;

        const int code = item->GetTag() - kCableTag;
        showCableMenu (code / kGridCells, code % kGridCells);
    });

    addCableItems (menu, cell);
    addRouteTargets (cell);
    GetUI()->CreatePopupMenu (*this, menu, cellRect (cell));
}

void ChainGridControl::showCableMenu (int from, int to)
{
    const auto& graph = handlers.graph();
    if (const char* problem = graph.cableProblem (from, to))
    {
        reportProblem (from, to, problem);
        return;
    }

    const WireMask mask = graph.route (from, to);
    menu.Clear();
    menu.SetFunction ([this, from, to, mask] (IPopupMenu* chosen) {
        const auto* item = chosen ? chosen->GetChosenItem() : nullptr;
        if (item && item->GetTag() == kChannelsTag)
            openPatch (from, to);
        else if (item && item->GetTag() >= 0 && handlers.graph().route (from, to) == mask)
            setRoute (from, to, static_cast<WireMask> (item->GetTag()));
    });

    const auto choice = [this] (const std::string& label, WireMask next, bool checked) {
        const int flags = checked ? IPopupMenu::Item::kChecked : IPopupMenu::Item::kNoFlags;
        menu.AddItem (new IPopupMenu::Item (label.c_str(), flags, next));
    };
    if (mask)
    {
        choice ("Delete Cable", 0, false);
        menu.AddSeparator();
    }
    const rr_channels* wet = handlers.wetChannels && ! graph.cells[(std::size_t) to].bypass
                                 ? handlers.wetChannels (to) : nullptr;
    menu.AddItem (new IPopupMenu::Item ("Channels...", IPopupMenu::Item::kNoFlags, kChannelsTag));
    const auto title = cellTitle (graph, from) + " to " + cellTitle (graph, to);
    menu.AddItem (title.c_str(), -1, IPopupMenu::Item::kTitle);
    const auto status = cellName (to) + " inputs: " + inputStatus (wet, incomingWires (graph, to));
    menu.AddItem (status.c_str(), -1, IPopupMenu::Item::kTitle);

    const auto preset = [&] (std::string label, WireMask next) {
        if (wet && next == recommendedRoute (*wet, 0))
            label += " (recommended for L alone)";
        if (wet && next == recommendedRoute (*wet, 1))
            label += " (recommended for R alone)";
        choice (label, next, mask == next);
    };
    preset ("Stereo: L to L, R to R", kWireStereo);
    preset ("Crossed: L to R, R to L", kWireLR | kWireRL);
    preset ("Copy left to both", kWireLL | kWireLR);
    preset ("Copy right to both", kWireRL | kWireRR);

    const auto addPins = [&] (bool edit) {
        menu.AddSeparator();
        for (int src = 0; src < 2; ++src)
            for (int dest = 0; dest < 2; ++dest)
            {
                const WireMask bit = wireBit (src, dest);
                const std::string pins = (src == 0 ? "L to " : "R to ") + inputPin (wet, dest);
                if (edit)
                    choice ((mask & bit ? "Remove " : "Add ") + pins, mask ^ bit, mask & bit);
                else
                    preset ("Only " + pins, bit);
            }
    };
    addPins (false);
    if (mask)
        addPins (true);
    GetUI()->CreatePopupMenu (*this, menu, cableEntryRect (from, to));
}
