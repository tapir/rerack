#pragma once

#include "LevelMeter.h"
#include "IControls.h"

#include <array>
#include <string>

namespace chainui
{
namespace ig = iplug::igraphics;

class StripPanel : public ig::IControl
{
public:
    void OnMouseDrag (float x, float y, float dX, float dY, const ig::IMouseMod& mod) override;
    void OnMouseUp (float x, float y, const ig::IMouseMod& mod) override;
    bool OnAccessibleAction (ig::EAccessibleAction action, int nodeIdx, double value) override;

protected:
    StripPanel (const ig::IRECT& bounds, int controls);
    static constexpr const char* kLinkTooltip =
        "Right-click to match L to R or R to L. Linking keeps offsets. Automation stays independent.";

    struct SlotRects
    {
        ig::IRECT value;
        ig::IRECT knob;
        ig::IRECT label;
        ig::IRECT field;
        ig::IRECT sync; // the chip under a knob that follows a note
    };

    // How a knob that can sync draws: the chip's text, and the value box's while a note drives it.
    struct SyncDraw
    {
        std::string chip;
        std::string text; // empty while the knob is Off or there is no tempo
        bool clamped = false;
    };

    // Slot `index` of the six columns by `rows` rows of `area`.
    static SlotRects slotRectsIn (const ig::IRECT& area, int index, int rows);
    // A value box, a knob and its name; or a folder field when `choice`.
    static void drawKnob (ig::IGraphics& graphics, const SlotRects& rects, const char* name, bool choice,
                          const iplug::IParam& param, const SyncDraw* sync = nullptr);
    static void drawFolder (ig::IGraphics& graphics, const ig::IRECT& bounds, const char* text);
    // The bars, clip lamps and name of one meter, filling `column`, on the scale of `unit`.
    static void drawMeterColumn (ig::IGraphics& graphics, const ig::IRECT& column, const char* name,
                                 const SideView& shown, int unit);

    virtual SlotRects stripRects (int control, int channel) const = 0;
    void drawStrip (ig::IGraphics& graphics, int slot);
    void addNode (ig::IAccessibleNodeList& nodes, const ig::IRECT& bounds,
                  const std::string& label, int param = -1);
    void addStripNodes (ig::IAccessibleNodeList& nodes, int slot);
    void focusAt (float x, float y);
    struct StripTarget
    {
        int control = -1;
        int channel = -1; // the link button
        ig::IRECT value;
        ig::IRECT knob;
    };
    StripTarget stripAt (int slot, float x, float y);
    bool pressStrip (int slot, float x, float y, const ig::IMouseMod& mod);
    bool resetStrip (int slot, float x, float y, int unit = -1, int effect = -1);
    bool finishStripEntry (int slot, const char* text);

    void writeParam (int param, double normalized, int partner = -1);
    void beginDrag (int param, int partner = -1);
    ig::IPopupMenu menu;

private:
    struct StripRow
    {
        std::array<SlotRects, 2> channels;
        ig::IRECT link;
        int count = 2;
        bool linked = false;
    };

    StripRow stripRow (int slot, int control);
    int partnerOf (int slot, const StripTarget& target);
    void showMatchMenu (int slot, int control);
    void sendValue (double normalized);
    void endDrag();

    const int stripControls;
    StripTarget editStrip;
    int editStripSlot = -1;
    int dragParam = -1;
    int dragPartner = -1;
    double dragValue = 0.0;
    double dragOffset = 0.0;
};
} // namespace chainui
