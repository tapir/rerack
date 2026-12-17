#pragma once

#include "BlockTempo.h"
#include "ChainGraph.h"
#include "EffectCatalog.h"
#include "KnobPages.h"
#include "StripPanel.h"
#include "TempoReport.h"
#include "TimeSync.h"

#include <functional>

namespace chainui
{
// The selected block's options: its name, TYPE selector and page list on the left, two rows of
// six knobs in the middle and the block's strip on the right. The knob slots are drawn, not
// attached, so selection and page changes only rebind them.
class KnobPanel final : public StripPanel
{
public:
    struct Handlers
    {
        std::function<const ChainGraph& ()> graph;
        std::function<bool (const ChainGraph&)> commit;
        std::function<int ()> selected;
        std::function<int ()> page;
        std::function<void (int)> setPage;
        std::function<SyncView (int slot, int knob)> syncView;
        std::function<bool (int slot, int knob, int note)> setSyncNote;
        std::function<BlockTempo (int slot)> blockTempo;
        std::function<double ()> rackTempo;
        std::function<bool (int slot, const BlockTempo&)> setBlockTempo;
        std::function<TempoReport (int slot, int knob)> tempoReport;
        std::function<const BlockView& (int slot)> meterView;
        std::function<void (int slot, int side)> clearMeter;
    };

    KnobPanel (const ig::IRECT& bounds, Handlers handlers);

    void Draw (ig::IGraphics& graphics) override;
    void GetAccessibleNodes (ig::IAccessibleNodeList& nodes) override;
    void OnMouseOver (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseDown (float x, float y, const ig::IMouseMod& mod) override;
    void OnMouseDblClick (float x, float y, const ig::IMouseMod& mod) override;
    void OnTextEntryCompletion (const char* text, int valIdx) override;

private:
    // The selected block and its page, resolved once per event.
    struct Block
    {
        const EffectInfo* info = nullptr;
        int unit = -1;
        int effect = -1;
        int slot = -1;
        int page = 0;
        KnobPages layout;

        const KnobPage& currentPage() const { return layout.pages[(std::size_t) page]; }

        explicit operator bool() const { return info != nullptr; }
    };

    Block block() const;
    ig::IRECT tileRect() const;
    ig::IRECT typeRect() const;
    ig::IRECT pagesRect() const;
    ig::IRECT pageRect (int index) const;
    ig::IRECT knobArea() const;
    ig::IRECT stripArea() const;
    ig::IRECT meterArea() const;
    ig::IRECT meterRect (int side) const;
    ig::IRECT footerRect() const;
    ig::IRECT tempoRect() const; // the block's tempo chip, under the strip
    int rowCount (const Block& selected) const;
    SlotRects slotRects (int index, int rows) const;
    SlotRects stripRects (int control, int channel) const override;
    int slotAt (float x, float y, int rows) const;

    int paramAt (const Block& selected, int index, const KnobDef*& knob) const;
    SyncDraw syncDrawOf (const Block& selected, int knobIndex);
    int linkedRaw (const Block& selected, const KnobDef& knob);

    void showTypeMenu (const Block& selected);
    void showChoiceMenu (int param, const KnobDef& knob, const ig::IRECT& bounds);
    void showSyncMenu (const Block& selected, int knobIndex, const ig::IRECT& bounds);
    void showTempoMenu (const Block& selected, const ig::IRECT& bounds);
    void editTempo (const Block& selected, const ig::IRECT& bounds);

    Handlers handlers;
    int editSlot = -1;
    int editTempoSlot = -1;
};
} // namespace chainui
