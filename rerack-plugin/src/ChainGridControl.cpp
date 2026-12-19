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
constexpr int kConnectTag = 1 << 20; // a connection target in a cell menu, above every effect tag
constexpr int kDeleteTag = -1;
constexpr int kBypassTag = -2;
constexpr int kDeleteCableTag = 0;

int inputCount (const ChainGraph& graph, int cell)
{
    int count = 0;
    for (int from = 0; from < kGridCells; ++from)
        if (graph.connected (from, cell))
            ++count;

    return count;
}

const InputMode& inputMode (const rr_channels& info, rr_input_mode requested)
{
    const auto selected = effectiveWetMode (info, requested);
    for (const auto& mode : kInputModes)
        if (mode.id == selected)
            return mode;
    return kInputModes[0];
}

const char* outputDescription (const rr_channels& info)
{
    switch (info.output)
    {
        case RR_OUT_MONO: return "Output is mono on both channels.";
        case RR_OUT_LEFT: return "Output is left only.";
        case RR_OUT_RIGHT: return "Output is right only.";
        default: return "Output is stereo.";
    }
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
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        const IRECT rect = cellRect (cell);
        graphics.FillRoundRect (kCellFill, rect, kCorner);
        graphics.DrawRoundRect (kCellEdge, rect.GetPadded (-0.5f), kCorner, nullptr, 1.f);
    }

    const int selected = handlers.selected();
    if (connection.picking && (selected != connection.anchor || GetUI()->GetKeyboardFocus() != this))
        finishConnection (-1);
    const auto drawConnections = [&] (bool backward) {
        for (int from = 0; from < kGridCells; ++from)
            for (int to = 0; to < kGridCells; ++to)
            {
                if (! graph.connected (from, to) || isBackward (from, to) != backward)
                    continue;
                const bool highlight = from == hoverFrom && to == hoverTo;
                const bool removing = connection.active()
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
        drawCell (graphics, graph, cell, outputs.any());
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

bool ChainGridControl::OnKeyDown (float, float, const IKeyPress& key)
{
    if (key.VK != kVK_ESCAPE || connection.anchor < 0)
        return false;
    const int origin = connection.anchor;
    finishConnection (-1);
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

        const bool missing = inputCount (graph, cell) == 0;
        std::string label;
        if (block.bypass)
            label = "Bypassed";
        else if (missing)
            label = "No input";
        else if (const auto* wet = wetInfo (cell))
            label = inputMode (*wet, block.wetMode).name;
        const IRECT tag (rect.L + 7.f, rect.B - 24.f, rect.R - 7.f, rect.B - 10.f);
        graphics.FillRoundRect (kBadgeFill, tag, 4.f);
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
        const bool remove = graph.connected (from, to);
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

void ChainGridControl::addConnectTargets (int cell)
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
                                                    kConnectTag + from * kGridCells + to));
        }
    }
}

const rr_channels* ChainGridControl::wetInfo (int cell) const
{
    return handlers.wetChannels ? handlers.wetChannels (cell) : nullptr;
}

void ChainGridControl::setWetMode (int cell, rr_input_mode mode)
{
    const auto& graph = handlers.graph();
    if (! graph.hasEffect (cell))
        return;

    const auto* wet = wetInfo (cell);
    if (wet == nullptr || ! (wet->supportedModes & mode))
        return;

    ChainGraph next = graph;
    const auto& block = next.cells[(std::size_t) cell];
    if (block.wetMode == mode
        || (block.wetMode == RR_MODE_NONE && effectiveWetMode (*wet, RR_MODE_NONE) == mode))
        return;
    if (! next.setWetMode (cell, mode))
        return;
    handlers.commit (next);
}

void ChainGridControl::setCable (int from, int to, bool connected)
{
    ChainGraph next = handlers.graph();
    if (next.connected (from, to) == connected)
        return;
    if (! next.setConnected (from, to, connected))
    {
        reportProblem (from, to, next.cableProblem (from, to));
        return;
    }
    if (! handlers.commit (next))
        return;

    if (connected || next.occupied (to))
        handlers.select (to);
    else if (handlers.selected() == to && ! hasCables (to))
        handlers.select (-1);
}

std::string ChainGridControl::channelHint (int cell) const
{
    const auto& graph = handlers.graph();
    const auto* wet = graph.hasEffect (cell) ? wetInfo (cell) : nullptr;
    if (wet == nullptr)
        return {};

    const auto& block = graph.cells[(std::size_t) cell];
    if (block.bypass)
        return cellName (cell) + ": Bypassed. Cables pass through unchanged.";

    const auto& mode = inputMode (*wet, block.wetMode);
    const int count = inputCount (graph, cell);
    std::string hint = cellName (cell) + ": ";
    if (count == 0)
        hint += "No input. ";
    else if (count > 1)
        hint += std::to_string (count) + " stereo cables summed. ";
    return hint + "Wet Input: " + mode.name + ". " + mode.help (*wet);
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

    const int inputs = inputCount (graph, cell);
    if (isSinkCell (cell))
        return (inputs == 0 ? std::string ("No input. ")
                : inputs == 1 ? std::string ("Stereo cable from 1 source. ")
                : std::to_string (inputs) + " stereo cables summed. ")
               + "Stereo output.";

    if (! graph.hasEffect (cell))
    {
        if (! hasCables (cell))
            return "Empty cell. Click to add an effect.";
        return "Junction. Stereo cables sum here. Click to insert an effect.";
    }

    const GridBlock& block = graph.cells[(std::size_t) cell];
    std::string text = inputs == 0 ? "No input. "
                       : inputs == 1 ? "Stereo cable from 1 source. "
                       : std::to_string (inputs) + " stereo cables summed. ";
    if (block.bypass)
        return text + "Bypassed. Both channels pass through unchanged.";
    if (const auto* wet = wetInfo (cell))
    {
        const auto& mode = inputMode (*wet, block.wetMode);
        text += std::string ("Wet Input: ") + mode.name + ". " + mode.help (*wet) + " ";
        text += outputDescription (*wet);
    }
    return text;
}

void ChainGridControl::OnMouseOver (float x, float y, const IMouseMod& mod)
{
    IControl::OnMouseOver (x, y, mod);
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
                    : graph.occupied (cell) ? cellDescription (cell).c_str()
                    : "Junction. Stereo cables sum here. Click to insert an effect.");
        return;
    }
    if (cableAt (x, y, hoverFrom, hoverTo))
    {
        const std::string text = cellTitle (graph, hoverFrom) + " to " + cellTitle (graph, hoverTo)
                                 + ": stereo cable. Double-click to disconnect; right-click for Delete Cable.";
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
    if (action != EAccessibleAction::Click || nodeIdx < 1 || nodeIdx > kGridCells)
        return false;
    const int cell = nodeIdx - 1;
    if (connection.picking)
        finishConnection (cell);
    else if (handlers.graph().hasEffect (cell))
    {
        handlers.select (cell);
        showBlockMenu (cell);
    }
    else if (isFixedCell (cell))
    {
        handlers.select (cell);
        showConnectionMenu (cell);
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

void ChainGridControl::finishConnection (int target)
{
    const int from = connection.from (target), to = connection.to (target);
    connection = {};
    handlers.report ("");
    SetDirty (false);
    if (target < 0 || from == to)
        return;
    if (const char* problem = handlers.graph().cableProblem (from, to))
        reportProblem (from, to, problem);
    else
        setCable (from, to, ! handlers.graph().connected (from, to));
}

void ChainGridControl::OnMouseDown (float x, float y, const IMouseMod& mod)
{
    const int cell = cellAt (x, y);
    const ChainGraph& graph = handlers.graph();
    if (connection.picking)
    {
        finishConnection (mod.R ? -1 : cell);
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
    if (! graph.occupied (cell) && ! junction && cableAt (x, y, from, to))
    {
        if (mod.R)
            showCableMenu (from, to);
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
            showConnectionMenu (cell);
        return;
    }
    if (cell < 0)
    {
        handlers.select (-1);
        return;
    }

    const bool input = ! isSourceCell (cell) && socketRect (cell, false).Contains (x, y);
    const bool output = ! isSinkCell (cell) && socketRect (cell, true).Contains (x, y);
    if (! graph.occupied (cell) && ! (junction && (input || output)))
    {
        handlers.select (-1);
        showPlaceMenu (cell);
        return;
    }
    handlers.select (cell);
    connection.anchor = cell;
    connection.output = ! input && ! isSinkCell (cell);
    connection.socket = input || output;
    downX = dragX = x;
    downY = dragY = y;
}

void ChainGridControl::OnMouseDblClick (float x, float y, const IMouseMod& mod)
{
    const int cell = cellAt (x, y);
    int from = -1, to = -1;
    if (! connection.active() && ! handlers.graph().occupied (cell)
        && ! (cell >= 0 && hasCables (cell)) && cableAt (x, y, from, to))
    {
        setCable (from, to, false);
        hoverFrom = hoverTo = -1;
    }
    else if (connection.picking)
        OnMouseDown (x, y, mod);
}

void ChainGridControl::OnMouseDrag (float x, float y, float, float, const IMouseMod&)
{
    dragX = x;
    dragY = y;
    if (connection.anchor < 0 || connection.picking)
        return;
    if (! connection.dragging && std::abs (x - downX) + std::abs (y - downY) < 5.f)
        return;
    connection.dragging = true;
    hoverCell = cellAt (x, y);
    SetDirty (false);
}

void ChainGridControl::OnMouseUp (float x, float y, const IMouseMod&)
{
    if (connection.dragging)
        finishConnection (cellAt (x, y));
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

        if (tag >= kConnectTag)
        {
            const int code = tag - kConnectTag;
            const int from = code / kGridCells;
            const int to = code % kGridCells;
            setCable (from, to, ! next.connected (from, to));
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

    menu.AddItem (new IPopupMenu::Item ("Delete", IPopupMenu::Item::kNoFlags, kDeleteTag));
    addConnectTargets (cell);
    GetUI()->CreatePopupMenu (*this, menu, cellRect (cell));
}

void ChainGridControl::showConnectionMenu (int cell)
{
    menu.Clear();
    menu.SetFunction ([this] (IPopupMenu* chosen) {
        const auto* item = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        if (item == nullptr || item->GetTag() < kConnectTag)
            return;
        const int code = item->GetTag() - kConnectTag;
        const int from = code / kGridCells;
        const int to = code % kGridCells;
        setCable (from, to, ! handlers.graph().connected (from, to));
    });
    addConnectTargets (cell);
    GetUI()->CreatePopupMenu (*this, menu, cellRect (cell));
}

void ChainGridControl::showCableMenu (int from, int to)
{
    const auto& graph = handlers.graph();
    if (! graph.connected (from, to))
        return;
    if (const char* problem = graph.cableProblem (from, to))
    {
        reportProblem (from, to, problem);
        return;
    }

    menu.Clear();
    menu.SetFunction ([this, from, to] (IPopupMenu* chosen) {
        const auto* item = chosen != nullptr ? chosen->GetChosenItem() : nullptr;
        if (item != nullptr && item->GetTag() == kDeleteCableTag)
            setCable (from, to, false);
    });
    menu.AddItem (new IPopupMenu::Item ("Delete Cable", IPopupMenu::Item::kNoFlags, kDeleteCableTag));
    GetUI()->CreatePopupMenu (*this, menu, cableEntryRect (from, to));
}
