#pragma once

#include "ChainGraph.h"
#include "LevelMeter.h"
#include "IControls.h"

#include <functional>
#include <string>

namespace chainui
{
namespace ig = iplug::igraphics;

struct InputMode
{
    rr_input_mode id;
    const char* name;
    const char* stereo;
    const char* mono = nullptr;

    std::string help (const rr_channels& info) const
    {
        const char* mapping = info.layout == RR_INPUT_MONO && mono ? mono : stereo;
        return std::string (mapping) + " Dry and bypass stay unchanged.";
    }
};

inline constexpr InputMode kInputModes[] = {
    { RR_MODE_STEREO, "Stereo", "L feeds the left input and R feeds the right." },
    { RR_MODE_AVERAGE, "Mono", "Both inputs receive (L + R) / 2.", "The effect receives (L + R) / 2." },
    { RR_MODE_LEFT, "Left", "Both inputs receive L.", "The effect receives L only." },
    { RR_MODE_RIGHT, "Right", "Both inputs receive R.", "The effect receives R only." },
    { RR_MODE_SWAP, "Swap", "R feeds the left input and L feeds the right." },
};

std::string cellTitle (const ChainGraph& graph, int cell);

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
    void OnMouseDblClick (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseDrag (float x, float y, float dX, float dY, const ig::IMouseMod& mod) override;
    void OnMouseUp (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseOver (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseOut() override;
    bool OnKeyDown (float x, float y, const iplug::IKeyPress& key) override;
    void GetAccessibleNodes (ig::IAccessibleNodeList& nodes) override;
    bool OnAccessibleAction (ig::EAccessibleAction action, int nodeIdx, double value) override;

private:
    friend class InputModeControl;
    const rr_channels* wetInfo (int cell) const;
    void setWetMode (int cell, rr_input_mode mode);
    void setCable (int from, int to, bool connected);
    ig::IRECT cellRect (int cell) const;
    ig::IRECT clipMarkerRect (int cell) const;
    ig::IRECT socketRect (int cell, bool output) const;
    void startConnection (int cell, bool output);
    void finishConnection (int target);
    void drawSockets (ig::IGraphics& graphics, const ChainGraph& graph, int cell) const;
    bool clipped (int cell) const;
    int cellAt (float x, float y) const;
    void drawCell (ig::IGraphics& graphics, const ChainGraph& graph, int cell, bool live) const;
    CableShape cableShape (int from, int to) const;
    void drawCable (ig::IGraphics& graphics, const CableShape& shape, const ig::IColor& color) const;
    bool cableAt (float x, float y, int& from, int& to) const;
    ig::IRECT cableEntryRect (int from, int to) const;
    bool hasCables (int cell) const;
    void addConnectTargets (int cell);
    std::string cellDescription (int cell) const;
    void showPlaceMenu (int cell);
    void showBlockMenu (int cell);
    void showConnectionMenu (int cell);
    void showCableMenu (int from, int to);
    void reportProblem (int from, int to, const char* problem) const;

    Handlers handlers;
    ig::IPopupMenu menu;
    struct Connection
    {
        int anchor = -1;
        bool output = true;
        bool socket = false;
        bool picking = false;
        bool dragging = false;

        bool active() const { return picking || dragging; }
        int from (int target) const { return output ? anchor : target; }
        int to (int target) const { return output ? target : anchor; }
    } connection;
    int hoverCell = -1;
    int hoverFrom = -1;
    int hoverTo = -1;
    float downX = 0.f;
    float downY = 0.f;
    float dragX = 0.f;
    float dragY = 0.f;
};
} // namespace chainui
