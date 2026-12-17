#pragma once

namespace chain_fixtures
{
inline Fixture reverb() { return find (kUnitIntellifex, "ifx_reverb"); }
inline Fixture voiceChorus() { return find (kUnitIntellifex, "ifx_chorus8"); }
} // namespace chain_fixtures
