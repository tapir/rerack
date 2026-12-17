#pragma once

namespace chain_fixtures
{
inline Fixture equalizer() { return find (kUnitGMajor2, "eq"); }
inline Fixture chorus() { return find (kUnitGMajor2, "cchorus"); }
inline constexpr int fadeGain = 1;
} // namespace chain_fixtures
