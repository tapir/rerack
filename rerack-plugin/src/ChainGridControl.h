#pragma once

#include "ChainGraph.h"
#include "LevelMeter.h"
#include "IControls.h"

#include <functional>
#include <string>

namespace chainui
{
namespace ig = iplug::igraphics;

// A cable as the control draws it: a cubic curve from the source cell to the target cell.
struct CableShape
{
    float x1 = 0.f;
    float y1 = 0.f;
    float c1x = 0.f;
    float c1y = 0.f;
    float c2x = 0.f;
    float c2y = 0.f;
    float x2 = 0.f;
    float y2 = 0.f;
};

// The 4x10 chain grid: cells, block tiles and the cables between them.
class ChainGridControl final : public ig::IControl
{
public:
    struct Handlers
    {
        std::function<const ChainGraph& ()> graph;
        std::function<bool (const ChainGraph&)> commit;
        std::function<int ()> selected;
        std::function<void (int)> select;
        std::function<void (const std::string&)> report; // a rejected edit, or "" to clear it
        std::function<const BlockView& (int slot)> meterView;
        std::function<void (int slot, int side)> clearMeter;
        std::function<const rr_channels* (int cell)> wetChannels;
    };

    ChainGridControl (const ig::IRECT& bounds, Handlers handlers);

    std::string channelHint (int cell) const;
    void Draw (ig::IGraphics& graphics) override;
    void OnMouseDown (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseDrag (float x, float y, float dX, float dY, const ig::IMouseMod& mod) override;
    void OnMouseUp (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseOver (float x, float y, const ig::IMouseMod& mod) override;
    bool OnKeyDown (float x, float y, const iplug::IKeyPress& key) override;
    void GetAccessibleNodes (ig::IAccessibleNodeList& nodes) override;
    bool OnAccessibleAction (ig::EAccessibleAction action, int nodeIdx, double value) override;

private:
    ig::IRECT cellRect (int cell) const;
    ig::IRECT clipMarkerRect (int cell) const;
    ig::IRECT socketRect (int cell, bool output) const;
    void openSocket (int cell, bool output);
    bool clipped (int cell) const;
    int cellAt (float x, float y) const;
    void drawCell (ig::IGraphics& graphics, const ChainGraph& graph, int cell, bool live) const;
    CableShape cableShape (int from, int to) const;
    void drawCable (ig::IGraphics& graphics, const CableShape& shape, const ig::IColor& color) const;
    ig::IRECT routeLabelRect (int from, int to) const;
    bool cableAt (float x, float y, int& from, int& to) const;
    ig::IRECT cableEntryRect (int from, int to) const;
    bool hasCables (int cell) const;
    void addCableItems (ig::IPopupMenu& parent, int cell) const;
    void addRouteTargets (int cell);
    std::string cellDescription (int cell) const;
    void setRoute (int from, int to, WireMask mask);

    void openPatch (int from, int to);
    void drawPatch (ig::IGraphics& graphics);
    void pressPatch (float x, float y);
    void showPlaceMenu (int cell);
    void showBlockMenu (int cell);
    void showCableListMenu (int cell);
    void showCableMenu (int from, int to);
    void reportProblem (int from, int to, const char* problem) const;

    Handlers handlers;
    ig::IPopupMenu menu;
    struct Patch
    {
        int from = -1;
        int to = -1;
        WireMask mask = 0;
        ChainGraph graph;
        int source = -1;
        bool mono = false;

        WireMask pins (int target) const
        {
            return target == 2 ? static_cast<WireMask> (wireBit (source, 0) | wireBit (source, 1))
                               : wireBit (source, target);
        }
    } patch;
    bool choosePins = false;
    bool fromSocket = false;
    int dragSource = -1;
    bool dragging = false;
    float downX = 0.f;
    float downY = 0.f;
    float dragX = 0.f;
    float dragY = 0.f;
};
} // namespace chainui
