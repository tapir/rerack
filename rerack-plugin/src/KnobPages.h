#pragma once

#include "EffectCatalog.h"

#include <array>
#include <cstddef>

namespace chainui
{
inline constexpr int kKnobColumns = 6;
inline constexpr int kKnobRows = 2;
inline constexpr int kKnobSlots = kKnobColumns * kKnobRows;
inline constexpr int kPageRows = 6;
inline constexpr int kPageColumns = 2;

struct KnobPage
{
    const char* name = "";
    int count = 0;
    std::array<int, kKnobSlots> knobs {};

    int knobAt (int index) const
    {
        return index >= 0 && index < count ? knobs[(std::size_t) index] : -1;
    }
};

struct KnobPages
{
    int count = 0;
    std::array<KnobPage, kPageRows * kPageColumns> pages {};

    void build (const EffectInfo& info)
    {
        count = 0;
        KnobPage page;
        const auto flush = [&] {
            if (page.count > 0 && count < (int) pages.size())
                pages[(std::size_t) count++] = page;
            page = {};
        };
        const auto add = [&] (int knob) {
            if (! info.knobs[knob].fixed && knob != info.bpmKnob && page.count < kKnobSlots)
                page.knobs[(std::size_t) page.count++] = knob;
        };

        if (info.pageCount > 0)
        {
            for (int index = 0; index < info.pageCount; ++index)
            {
                const auto& group = info.pages[index];
                page.name = group.name;
                for (int i = 0; i < group.knobCount; ++i)
                    add (group.knobs[i]);
                flush();
            }
            return;
        }

        static constexpr const char* names[] = { "Page 1", "Page 2", "Page 3", "Page 4",
                                                 "Page 5", "Page 6", "Page 7", "Page 8",
                                                 "Page 9", "Page 10", "Page 11", "Page 12" };
        static_assert (std::size (names) == kPageRows * kPageColumns);
        for (int knob = 0; knob < info.knobCount && count < (int) pages.size(); ++knob)
        {
            page.name = names[count];
            add (knob);
            if (page.count == kKnobSlots)
                flush();
        }
        flush();
    }
};
} // namespace chainui
