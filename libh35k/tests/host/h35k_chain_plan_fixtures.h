#pragma once

namespace chain_fixtures
{
inline Fixture shifter() { return find (kUnitH3500, "h35k_diatonicshift"); }
inline Fixture dualShifter() { return find (kUnitH3500, "h35k_dualshift"); }
inline Fixture phaser() { return find (kUnitH3500, "h35k_phaser"); }
} // namespace chain_fixtures
