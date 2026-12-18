#include "ChainGridControl.h"

#include "ChainEditor.h"
#include "ParamLayout.h"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace iplug;
using namespace igraphics;
using namespace chainui;

std::string chainui::cellTitle (const ChainGraph& graph, int cell)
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
const IColor kFocusCable (255, 93, 197, 234);
const IColor kDisconnect (255, 255, 110, 106);
const IColor kSocket (255, 18, 24, 31);
// A backward cable crosses rows, so it runs over them in its own colour.
const IColor kBackwardCable (215, 214, 160, 226);
const IColor kBadgeFill (212, 16, 18, 22);
const IColor kDryText (255, 189, 226, 242);
const IColor kLevelTrack (170, 16, 18, 22);
const IColor kLevelFill (255, 112, 210, 150);
const IColor kClipFill (255, 226, 52, 52);

constexpr float kCorner = 8.f;
constexpr float kGap = 6.f;
constexpr float kHitDistance = 5.f;
constexpr int kCableTag = 1 << 20; // a cable entry in a cell menu, above every effect tag
constexpr int kDeleteTag = -1;
constexpr int kBypassTag = -2;
constexpr WireMask kToLeft = kWireLL | kWireRL;
constexpr WireMask kToRight = kWireLR | kWireRR;

constexpr int kChannelsTag = -3;
enum PatchButton { kPair, kAverage, kSum, kSwap, kClear, kCancel, kApply, kButtons };
constexpr const char* kButtonNames[] = { "Stereo", "Mono", "Sum L+R", "Swap", "Clear", "Cancel", "Apply" };
constexpr WireMask kButtonMasks[] = { kWireStereo, kWireAverage, kWireAll, kWireLR | kWireRL, 0 };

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
        const float x = panel.L + 26.f + 86.f * static_cast<float> (i) + (i >= kCancel ? 12.f : 0.f);
        return { x, panel.B - 46.f, x + 80.f, panel.B - 14.f };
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

const char* modeName (WireMask mask)
{
    const auto* mode = inputMode (mask);
    return mode ? mode->name : mask == kWireAll ? "Sum L+R" : "Custom";
}

const char* monoLabel (const rr_channels& info, const GridBlock& block)
{
    const auto* mode = inputMode (modePins (effectiveMonoMode (info, block.monoMode)));
    return mode ? mode->label (true) : "Mono";
}

std::string routeLabel (WireMask mask)
{
    if (mask == kWireAverage)
        return "Mono: (L+R)/2";
    if (inputMode (mask) || mask == kWireAll)
        return modeName (mask);

    std::string label;
    for (int dest = 0; dest < 2; ++dest)
    {
        const auto lane = mask & wireLane (dest);
        if (! lane) continue;
        if (! label.empty()) label += ", ";
        label += dest ? "R: " : "L: ";
        label += lane & wireHalf (dest) ? "(L+R)/2" : lane == wirePins (dest) ? "L+R"
                 : lane & wireBit (0, dest) ? "L" : "R";
    }
    return label;
}

std::string inputPin (const rr_channels* info, int channel)
{
    const std::string pin = channel == 0 ? "L" : "R";
    if (! info || info->layout == RR_INPUT_MONO || info->layout == RR_INPUT_STEREO)
        return pin;
    return pin + " (" + channelRole (channel == 0 ? info->left : info->right) + ")";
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

    const float bend = std::clamp (std::abs (to.L - from.R) * 0.5f, 4.f, 120.f);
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
    if (y > top + height)
        return -1;
    if (x > left + width)
    {
        if (! connection.active() || col + 1 >= kGridCols)
            return -1;
        const int target = cellIndex (row, connection.output ? col + 1 : col);
        return socketRect (target, ! connection.output).Contains (x, y) ? target : -1;
    }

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

    const int selected = handlers.selected();
    if (connection.picking && (selected != connection.anchor || GetUI()->GetKeyboardFocus() != this))
        finishConnection (-1, false);
    const int source = inputSource (selected);
    const auto drawConnections = [&] (bool backward) {
        for (int from = 0; from < kGridCells; ++from)
            for (int to = 0; to < kGridCells; ++to)
            {
                if (! graph.connected (from, to) || isBackward (from, to) != backward)
                    continue;
                const bool highlight = (from == hoverFrom && to == hoverTo)
                                       || (from == source && to == selected);
                const bool removing = connection.active() && ! connection.advanced
                                      && connection.from (hoverCell) == from && connection.to (hoverCell) == to;
                drawCable (graphics, cableShape (from, to), removing ? kDisconnect : highlight ? kFocusCable
                                                           : backward ? kBackwardCable : kCable);
            }
    };
    drawConnections (false);

    std::array<int, kGridCells> order {};
    const auto live = graph.validateAndOrder (order) ? graph.liveRoutes (order) : WireTable {};
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        const auto& outputs = live[static_cast<std::size_t> (cell)];
        drawCell (graphics, graph, cell, std::any_of (outputs.begin(), outputs.end(),
                                                     [] (WireMask mask) { return mask != 0; }));
    }
    drawConnections (true);

    if (connection.active() && hoverCell != connection.anchor)
    {
        const int from = connection.from (hoverCell);
        const int to = connection.to (hoverCell);
        if (hoverCell >= 0 && graph.canConnect (from, to) && ! graph.connected (from, to))
            drawCable (graphics, cableShape (from, to), kLevelFill);
        else if (connection.dragging && hoverCell < 0)
        {
            const IRECT end (dragX, dragY, dragX, dragY);
            const auto start = cellRect (connection.anchor);
            drawCable (graphics, connection.output ? shapeBetween (start, end, false)
                                                   : shapeBetween (end, start, false), kCableDrag);
        }
    }
    for (int cell = 0; cell < kGridCells; ++cell)
        drawSockets (graphics, graph, cell);
}

void ChainGridControl::openPatch (int from, int to)
{
    const auto& graph = handlers.graph();
    if (const char* problem = graph.cableProblem (from, to))
    {
        reportProblem (from, to, problem);
        return;
    }
    if (connection.active())
        finishConnection (-1, false);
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
    layout.mono = patch.mono = wet && wet->layout == RR_INPUT_MONO && ! bypass;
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
                if ((mask & wireBit (src, dest)) && (! src || ! (mask & wireHalf (dest))))
                    ++counts[dest];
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
    if (patch.mono)
        hint = std::string ("Wet: ") + monoLabel (*wet, patch.graph.cells[(std::size_t) patch.to])
               + " after cable routing. Pin edits affect dry and bypass too.";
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
    line (174.f, summary + "    |    " + (patch.mask == kWireAll ? "Adds both channels at unity (+6 dB vs Mono)."
                                          : "Changes are silent until Apply."), kSelect);
    for (int i = 0; i < kButtons; ++i)
    {
        const IRECT button = layout.button (i);
        const bool active = i < kCancel && kButtonMasks[i] == patch.mask;
        graphics.FillRoundRect (i == kApply ? kInputFill : active ? kOutputFill : kCellEdge, button, 5.f);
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
    else
    {
        for (int i = 0; i < kCancel; ++i)
            if (layout.button (i).Contains (x, y))
                patch.mask = kButtonMasks[i];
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
    if (key.VK != kVK_ESCAPE || (patch.from < 0 && connection.anchor < 0))
        return false;
    const int origin = patch.from >= 0 ? patch.from : connection.anchor;
    if (patch.from >= 0)
    {
        GetUI()->SetModalControl (nullptr);
        patch.from = -1;
    }
    else
        finishConnection (-1, false);
    GetUI()->SetKeyboardFocus (this, origin + 1, false);
    SetDirty (false);
    return true;
}

void ChainGridControl::drawCell (IGraphics& graphics, const ChainGraph& graph, int cell, bool live) const
{
    const IRECT rect = cellRect (cell);

    if (isFixedCell (cell))
    {
        graphics.FillRoundRect (cell == kInputCell ? kInputFill : kOutputFill, rect, kCorner);
        graphics.DrawText (IText (16.f, kTileText), cell == kInputCell ? "In" : "Out", rect);
    }
    else if (graph.hasEffect (cell))
    {
        const GridBlock& block = graph.cells[(std::size_t) cell];
        const EffectInfo& info = getEffectInfo (block.unit, block.effect);
        const float alpha = ! live ? 0.35f : block.bypass ? 0.5f : 1.f;
        graphics.FillRoundRect (familyColor (info).WithOpacity (alpha), rect, kCorner);
        const bool clip = clipped (cell);
        const IRECT title (rect.L + 7.f, rect.T + 1.f, rect.R - (clip ? 16.f : 7.f), rect.B - 22.f);
        const auto name = tileText (info).WithFGColor (kTileText.WithOpacity (std::max (alpha, 0.75f)));
        // NanoVG centers multiline text half a line above the supplied midpoint.
        graphics.DrawMultiLineText (name, info.name, title.GetTranslated (0.f, name.mSize * 0.5f));

        const auto mask = graph.route (inputSource (cell), cell);
        const auto& infoIn = inputs (cell);
        std::string label;
        if (block.bypass)
            label = "Bypassed";
        else if (infoIn.layout == RR_INPUT_GENERATOR || infoIn.layout == RR_INPUT_SPECIALIZED)
            label = channelBadge (infoIn);
        else if (! mask)
            label = "No input";
        else if (infoIn.layout == RR_INPUT_MONO)
            label = monoLabel (infoIn, block);
        else
        {
            label = modeName (mask);
            for (int from = 0; from < kGridCells; ++from)
                if (graph.connected (from, cell) && graph.route (from, cell) != mask)
                    label = "Mixed";
        }
        const IRECT tag (rect.L + 7.f, rect.B - 24.f, rect.R - 7.f, rect.B - 10.f);
        graphics.FillRoundRect (kBadgeFill, tag, 4.f);
        const bool missing = ! mask && infoIn.layout != RR_INPUT_GENERATOR;
        graphics.DrawText (IText (11.f, block.bypass || missing ? kSelect : kTileText), label.c_str(), tag);
        if (handlers.meterView && ! block.bypass)
        {
            const BlockView& view = handlers.meterView (block.slot);
            const float level = std::max (view.out.traces[0].levelDb, view.out.traces[1].levelDb);
            const IRECT track (tag.L, rect.B - 8.f, tag.R, rect.B - 5.f);
            graphics.FillRoundRect (kLevelTrack, track, 1.5f);
            const float fraction = meterFraction (level, block.unit);
            if (fraction > 0.f)
                graphics.FillRoundRect (level >= 0.f ? kClipFill : kLevelFill,
                                        track.FracRect (EDirection::Horizontal, fraction), 1.5f);
        }
        if (clip)
            graphics.FillRoundRect (kClipFill, clipMarkerRect (cell), 3.f);
    }
    else if (hasCables (cell))
    {
        graphics.DrawLine (kCable, rect.L, rect.MH(), rect.R, rect.MH(), nullptr, 2.f);
        graphics.FillCircle (kCable, rect.MW(), rect.MH(), 4.f);
    }
    else if (! connection.active() && hoverCell == cell && hoverFrom < 0)
    {
        graphics.DrawRoundRect (kFocusCable, rect.GetPadded (-0.5f), kCorner);
        graphics.DrawText (IText (21.f, kFocusCable), "+", rect.GetTranslated (0.f, -14.f));
    }
    if (cell == handlers.selected())
        graphics.DrawRoundRect (kSelect, rect.GetPadded (-1.5f), kCorner, nullptr, 2.5f);
}

IRECT ChainGridControl::socketRect (int cell, bool output) const
{
    const IRECT rect = cellRect (cell);
    const float x = output ? rect.R - 5.f : rect.L + 5.f;
    return { x - 8.f, rect.MH() - 12.f, x + 8.f, rect.MH() + 12.f };
}

void ChainGridControl::drawSockets (IGraphics& graphics, const ChainGraph& graph, int cell) const
{
    const bool target = connection.active() && connection.anchor != cell;
    const bool hover = hoverCell == cell;
    if (! graph.occupied (cell) && ! hasCables (cell) && ! (target && hover))
        return;

    if (target)
    {
        const int from = connection.from (cell);
        const int to = connection.to (cell);
        if (! graph.canConnect (from, to))
            return;
        const bool remove = graph.connected (from, to) && ! connection.advanced;
        const IColor color = remove ? kDisconnect : kLevelFill;
        if (hover)
            graphics.DrawRoundRect (color, cellRect (cell).GetPadded (-1.f), kCorner, nullptr, 2.f);
        const auto port = socketRect (cell, ! connection.output);
        const float x = port.MW(), y = port.MH();
        graphics.FillCircle (kSocket, x, y, 9.f);
        graphics.FillCircle (color, x, y, 7.f);
        if (remove)
        {
            graphics.DrawLine (kSocket, x - 3.f, y - 3.f, x + 3.f, y + 3.f, nullptr, 2.f);
            graphics.DrawLine (kSocket, x - 3.f, y + 3.f, x + 3.f, y - 3.f, nullptr, 2.f);
        }
        else
        {
            graphics.DrawLine (kSocket, x - 4.f, y, x + 4.f, y, nullptr, 2.f);
            graphics.DrawLine (kSocket, x, y - 4.f, x, y + 4.f, nullptr, 2.f);
        }
        return;
    }
    for (const bool output : { false, true })
    {
        if (output ? isSinkCell (cell) : isSourceCell (cell))
            continue;
        const auto port = socketRect (cell, output);
        const bool anchor = connection.active() && connection.output == output;
        const bool focus = hover || cell == handlers.selected();
        graphics.FillCircle (kSocket, port.MW(), port.MH(), focus ? 7.f : 5.f);
        graphics.FillCircle (anchor ? kSelect : focus ? kFocusCable : kDryText,
                             port.MW(), port.MH(), focus ? 4.5f : 2.8f);
    }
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

bool ChainGridControl::cableAt (float x, float y, int& from, int& to) const
{
    const ChainGraph& graph = handlers.graph();
    float nearest = kHitDistance;

    for (int source = 0; source < kGridCells; ++source)
    {
        for (int target = 0; target < kGridCells; ++target)
        {
            if (! graph.connected (source, target))
                continue;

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

        const std::string text = "To " + cellTitle (graph, to) + ": " + modeName (graph.route (cell, to));
        parent.AddItem (new IPopupMenu::Item (text.c_str(), IPopupMenu::Item::kNoFlags,
                                             kCableTag + cell * kGridCells + to));
    }

    for (int from = 0; from < kGridCells; ++from)
    {
        if (! graph.connected (from, cell))
            continue;

        const std::string text = "From " + cellTitle (graph, from) + ": " + modeName (graph.route (from, cell));
        parent.AddItem (new IPopupMenu::Item (text.c_str(), IPopupMenu::Item::kNoFlags,
                                             kCableTag + from * kGridCells + cell));
    }
}

void ChainGridControl::addRouteTargets (int cell)
{
    const ChainGraph& graph = handlers.graph();
    auto* targets = new IPopupMenu();
    menu.AddItem (isSinkCell (cell) ? "Connect from" : "Connect to", targets);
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

const rr_channels& ChainGridControl::inputs (int to) const
{
    static constexpr rr_channels bus { RR_IN_STEREO, RR_OUT_STEREO, RR_CH_AUDIO, RR_CH_AUDIO,
                                       "Stereo bus", RR_STEREO_INPUT };
    const auto* wet = handlers.wetChannels ? handlers.wetChannels (to) : nullptr;
    return wet ? *wet : bus;
}

void ChainGridControl::setMode (int from, int to, rr_input_mode mode)
{
    const auto& info = inputs (to);
    if (! (info.supportedModes & mode))
        return;
    if (info.layout == RR_INPUT_STEREO)
        setRoute (from, to, modePins (mode));
    else if (info.layout == RR_INPUT_MONO)
    {
        ChainGraph next = handlers.graph();
        if (effectiveMonoMode (info, next.cells[(std::size_t) to].monoMode) != mode
            && next.setMonoMode (to, mode))
            handlers.commit (next);
    }
}

int ChainGridControl::inputSource (int to) const
{
    const auto& graph = handlers.graph();
    if (to < 0 || isSourceCell (to))
        return -1;
    if (selectedTarget == to && graph.connected (selectedSource, to))
        return selectedSource;
    for (int from = 0; from < kGridCells; ++from)
        if (graph.connected (from, to))
            return from;
    return -1;
}

void ChainGridControl::selectInput (int from, int to)
{
    selectedSource = from;
    selectedTarget = to;
    handlers.select (to);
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
    if (! handlers.commit (next))
        return;
    if (next.occupied (to) || mask)
        selectInput (from, to);
    else if (handlers.selected() == to && ! hasCables (to))
        handlers.select (-1);
}

std::string ChainGridControl::channelHint (int cell) const
{
    const auto& graph = handlers.graph();
    const auto* wet = handlers.wetChannels ? handlers.wetChannels (cell) : nullptr;
    if (! wet || ! graph.hasEffect (cell))
        return {};
    const auto feeds = incomingWires (graph, cell);
    const auto& block = graph.cells[(std::size_t) cell];
    if (block.bypass)
        return cellName (cell) + ": Bypassed. Cables pass through unchanged.";
    if (wet->layout == RR_INPUT_GENERATOR)
        return "Generator: no wet input required. Incoming cables feed dry and bypass only.";
    if (! feeds)
        return cellName (cell) + ": No input. Click the left socket to choose a source.";
    if (wet->layout == RR_INPUT_MONO)
    {
        const auto mode = effectiveMonoMode (*wet, block.monoMode);
        if ((mode == RR_MODE_LEFT && ! (feeds & kToLeft))
            || (mode == RR_MODE_RIGHT && ! (feeds & kToRight)))
            return cellName (cell) + ": Selected wet channel is not wired.";
        return std::string ("Wet: ") + monoLabel (*wet, block)
               + " after cable routing. Dry and bypass keep both channels.";
    }
    const std::string prefix = graph.route (inputSource (cell), cell) == kWireAll
                                   ? "Sum L+R adds both channels at unity. " : "";
    return prefix + "Wet: " + (wet->detail ? wet->detail : channelBadge (*wet));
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
        return "Stereo input. Click the output socket or drag to a block.";

    const bool effect = graph.hasEffect (cell);
    const rr_channels* wet = effect && handlers.wetChannels ? handlers.wetChannels (cell) : nullptr;
    std::string text = inputStatus (wet, incomingWires (graph, cell)) + ". ";
    if (! effect)
        return text + "Right-click for connections.";
    if (graph.cells[static_cast<std::size_t> (cell)].bypass)
        text += "Bypassed. ";
    if (wet && wet->layout == RR_INPUT_MONO)
        return text + channelHint (cell);
    if (wet)
    {
        text += "Wet: " + channelBadge (*wet) + ". ";
        if (wet->detail)
            text += wet->detail;
    }
    return text + " Input routing also applies to dry and bypass audio.";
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
    hoverCell = cell;
    hoverFrom = hoverTo = -1;
    SetDirty (false);
    if (connection.active())
    {
        const int from = connection.from (cell), to = connection.to (cell);
        if (cell < 0 || cell == connection.anchor)
            SetTooltip ("Click to cancel.");
        else if (const char* problem = graph.cableProblem (from, to))
            SetTooltip (problem);
        else
        {
            const std::string action = graph.connected (from, to) ? "Disconnect " : "Connect ";
            SetTooltip ((action + cellTitle (graph, from) + " to " + cellTitle (graph, to)).c_str());
        }
        return;
    }
    if (graph.occupied (cell) || (cell >= 0 && hasCables (cell)))
    {
        const bool output = ! isSinkCell (cell) && socketRect (cell, true).Contains (x, y);
        const bool input = ! isSourceCell (cell) && socketRect (cell, false).Contains (x, y);
        SetTooltip (output ? "Click to choose a destination. Drag to connect directly."
                    : input ? "Click to choose a source. Drag to connect directly."
                    : graph.occupied (cell) ? cellDescription (cell).c_str() : "Junction. Click to insert an effect.");
        return;
    }
    if (cableAt (x, y, hoverFrom, hoverTo))
    {
        const std::string text = cellTitle (graph, hoverFrom) + " to " + cellTitle (graph, hoverTo) + ": "
                                 + modeName (graph.route (hoverFrom, hoverTo))
                                 + ". Click to select. Double-click to disconnect. Right-click for options.";
        SetTooltip (text.c_str());
    }
    else
        SetTooltip ("Click to add an effect.");
}

void ChainGridControl::OnMouseOut()
{
    hoverCell = hoverFrom = hoverTo = -1;
    IControl::OnMouseOut();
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
    if (connection.picking)
        finishConnection (cell, false);
    else if (handlers.graph().hasEffect (cell))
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

void ChainGridControl::startConnection (int cell, bool output)
{
    connection = {};
    connection.anchor = cell;
    connection.output = output;
    connection.picking = true;
    GetUI()->SetKeyboardFocus (this, cell + 1, false);
    const auto title = cellTitle (handlers.graph(), cell);
    handlers.report ((output ? "Connect from " : "Connect to ") + title
                     + "    |    Click + to connect, x to disconnect, or Esc to cancel.");
    SetDirty (false);
}

void ChainGridControl::finishConnection (int target, bool advanced)
{
    const int from = connection.from (target), to = connection.to (target);
    connection = {};
    handlers.report ("");
    SetDirty (false);
    if (target < 0 || from == to)
        return;
    if (advanced)
        openPatch (from, to);
    else if (const char* problem = handlers.graph().cableProblem (from, to))
        reportProblem (from, to, problem);
    else
    {
        const auto& info = inputs (to);
        const auto mask = info.layout == RR_INPUT_STEREO || info.layout == RR_INPUT_SPECIALIZED
                              ? modePins (info.defaultMode) : kWireStereo;
        setRoute (from, to, handlers.graph().connected (from, to) ? 0 : mask);
    }
}

void ChainGridControl::OnMouseDown (float x, float y, const IMouseMod& mod)
{
    const int cell = cellAt (x, y);
    const ChainGraph& graph = handlers.graph();
    if (patch.from >= 0)
    {
        pressPatch (x, y);
        return;
    }
    if (connection.picking)
    {
        finishConnection (mod.R ? -1 : cell, mod.S);
        return;
    }
    connection = {};
    if (cell >= 0)
        GetUI()->SetKeyboardFocus (this, cell + 1, false);
    if (! mod.R && cell >= 0 && clipped (cell) && clipMarkerRect (cell).Contains (x, y))
    {
        const int slot = graph.cells[(std::size_t) cell].slot;
        handlers.clearMeter (slot, MeterBank::kIn);
        handlers.clearMeter (slot, MeterBank::kOut);
        return;
    }

    const bool junction = cell >= 0 && ! graph.occupied (cell) && hasCables (cell);
    int from = -1, to = -1;
    if (! graph.occupied (cell) && ! junction && ! mod.S && cableAt (x, y, from, to))
    {
        if (mod.R)
            showCableMenu (from, to);
        else
            selectInput (from, to);
        return;
    }
    if (mod.R)
    {
        if (graph.hasEffect (cell))
        {
            handlers.select (cell);
            showBlockMenu (cell);
        }
        else if (cell >= 0)
            showCableListMenu (cell);
        return;
    }
    if (cell < 0)
    {
        handlers.select (-1);
        return;
    }

    const bool input = ! isSourceCell (cell) && socketRect (cell, false).Contains (x, y);
    const bool output = ! isSinkCell (cell) && socketRect (cell, true).Contains (x, y);
    if (! graph.occupied (cell) && ! mod.S && ! (junction && (input || output)))
    {
        handlers.select (-1);
        showPlaceMenu (cell);
        return;
    }
    handlers.select (cell);
    connection.anchor = cell;
    connection.output = ! input && ! isSinkCell (cell);
    connection.socket = input || output;
    connection.advanced = mod.S;
    downX = dragX = x;
    downY = dragY = y;
}

void ChainGridControl::OnMouseDblClick (float x, float y, const IMouseMod& mod)
{
    const int cell = cellAt (x, y);
    int from = -1, to = -1;
    if (patch.from < 0 && ! connection.active() && ! handlers.graph().occupied (cell)
        && ! (cell >= 0 && hasCables (cell)) && cableAt (x, y, from, to))
    {
        setRoute (from, to, 0);
        hoverFrom = hoverTo = -1;
    }
    else if (connection.picking || patch.from >= 0)
        OnMouseDown (x, y, mod);
}

void ChainGridControl::OnMouseDrag (float x, float y, float, float, const IMouseMod& mod)
{
    dragX = x;
    dragY = y;
    if (patch.from >= 0)
    {
        SetDirty (false);
        return;
    }
    if (connection.anchor < 0 || connection.picking)
        return;
    if (! connection.dragging && std::abs (x - downX) + std::abs (y - downY) < 5.f)
        return;
    connection.advanced |= mod.S;
    connection.dragging = true;
    hoverCell = cellAt (x, y);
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
            for (int ch = 0; ch < 2; ++ch)
                if ((patch.mask & wirePins (ch)) != wirePins (ch))
                    patch.mask = static_cast<WireMask> (patch.mask & ~wireHalf (ch));
        }
        patch.source = -1;
        SetDirty (false);
        return;
    }

    if (connection.dragging)
        finishConnection (cellAt (x, y), connection.advanced || mod.S);
    else if (connection.socket)
        startConnection (connection.anchor, connection.output);
    else if (! connection.picking)
        connection = {};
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
        menu.AddItem ("Connections", cables);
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
    menu.AddItem (new IPopupMenu::Item ("Advanced routing...", IPopupMenu::Item::kNoFlags, kChannelsTag));
    const auto title = cellTitle (graph, from) + " to " + cellTitle (graph, to);
    const auto& info = inputs (to);
    if (info.layout == RR_INPUT_STEREO)
    {
        menu.AddItem (title.c_str(), -1, IPopupMenu::Item::kTitle);
        for (const auto& mode : kInputModes)
            if (info.supportedModes & mode.id)
                choice (mode.name, modePins (mode.id), mask == modePins (mode.id));
    }
    else if (! mask)
        choice ("Connect " + title, info.layout == RR_INPUT_SPECIALIZED
                    ? modePins (info.defaultMode) : kWireStereo, false);
    GetUI()->CreatePopupMenu (*this, menu, cableEntryRect (from, to));
}
