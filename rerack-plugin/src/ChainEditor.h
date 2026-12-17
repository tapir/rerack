#pragma once

#include "EffectCatalog.h"
#include "IControls.h"

namespace chainui
{
namespace ig = iplug::igraphics;

// Effect menu item tags carry the unit and the effect, so one menu can list every unit.
constexpr int effectTag (int unit, int effect) { return (unit << 16) | effect; }
constexpr int effectTagUnit (int tag) { return tag >> 16; }
constexpr int effectTagEffect (int tag) { return tag & 0xFFFF; }

// Colour of an effect's tile, keyed off its family so a family reads as one group.
const ig::IColor& familyColor (const EffectInfo& info);

// Unit -> family -> effect, with the current block's effect checked.
void fillEffectMenu (ig::IPopupMenu& menu, int currentUnit, int currentEffect);
} // namespace chainui
