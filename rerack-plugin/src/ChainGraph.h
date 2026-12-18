#pragma once

#include <rr_device.h>
#include <rr_limits.h>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <vector>

constexpr int kGridRows = 4;
constexpr int kGridCols = 10;
constexpr int kGridCells = kGridRows * kGridCols;
constexpr int kInputCell = 1 * kGridCols; // B1
constexpr int kOutputCell = 1 * kGridCols + kGridCols - 1; // B10
// Two short of the placeable cells: the host parameter layout holds 36 slot banks.
constexpr int kBlockSlots = 36;
constexpr int kBlockKnobs = RR_MAX_KNOBS;

constexpr int cellIndex (int row, int col) { return row * kGridCols + col; }
constexpr int cellRow (int cell) { return cell / kGridCols; }
constexpr int cellCol (int cell) { return cell % kGridCols; }

constexpr bool isSourceCell (int cell) { return cell == kInputCell; }
constexpr bool isSinkCell (int cell) { return cell == kOutputCell; }
constexpr bool isFixedCell (int cell) { return isSourceCell (cell) || isSinkCell (cell); }

using WireMask = uint8_t;
inline constexpr WireMask kWireLL = 1, kWireLR = 2, kWireRL = 4, kWireRR = 8;
inline constexpr WireMask kWireStereo = kWireLL | kWireRR;
inline constexpr WireMask kWireAll = kWireLL | kWireLR | kWireRL | kWireRR;

constexpr WireMask wireBit (int source, int dest)
{
    return source >= 0 && source < 2 && dest >= 0 && dest < 2
               ? static_cast<WireMask> (1u << (source * 2 + dest)) : WireMask { 0 };
}

constexpr WireMask wireHalf (int dest) { return dest == 0 ? 0x10 : 0x20; }
constexpr WireMask wirePins (int dest) { return wireBit (0, dest) | wireBit (1, dest); }
constexpr WireMask wireLane (int dest) { return wirePins (dest) | wireHalf (dest); }
inline constexpr WireMask kWireAverage = wireLane (0) | wireLane (1);

constexpr bool validWireMask (WireMask mask)
{
    if (mask > kWireAverage) return false;
    for (int dest = 0; dest < 2; ++dest)
        if ((mask & wireHalf (dest)) && (mask & wireLane (dest)) != wireLane (dest))
            return false;
    return true;
}

constexpr WireMask rolePins (rr_input_mode mode, int dest)
{
    return mode == RR_MODE_AVERAGE ? wireLane (dest)
           : mode == RR_MODE_LEFT ? wireBit (0, dest)
           : mode == RR_MODE_RIGHT ? wireBit (1, dest) : WireMask { 0 };
}

constexpr WireMask modePins (rr_input_mode mode)
{
    if (mode == RR_MODE_STEREO) return kWireStereo;
    if (mode == RR_MODE_SWAP) return kWireLR | kWireRL;
    return rolePins (mode, 0) | rolePins (mode, 1);
}

inline void addWires (WireMask mask, float left, float right, float& outLeft, float& outRight)
{
    if (mask & wireHalf (0))
        outLeft += 0.5f * (left + right);
    else
    {
        if (mask & kWireLL) outLeft += left;
        if (mask & kWireRL) outLeft += right;
    }
    if (mask & wireHalf (1))
        outRight += 0.5f * (left + right);
    else
    {
        if (mask & kWireLR) outRight += left;
        if (mask & kWireRR) outRight += right;
    }
}

using WireTable = std::array<std::array<WireMask, kGridCells>, kGridCells>;

struct GridBlock
{
    int8_t unit = -1; // -1: no effect
    int16_t effect = -1;
    int8_t slot = -1; // the block's knob parameter bank
    bool bypass = false; // stored but switched off: passes its input through
    rr_input_mode monoMode = RR_MODE_NONE; // Wet only, after the cable sum. NONE follows the device.
};

// The chain grid: effect blocks in cells, and plain channel wires between them. Wires may run in any
// direction or touch empty cells, but the graph stays acyclic.
struct ChainGraph
{
    std::array<GridBlock, kGridCells> cells {};
    WireTable wires {};

    static ChainGraph makeDefault(); // In wired straight to Out

    bool hasEffect (int cell) const;
    bool occupied (int cell) const; // a fixed cell or an effect
    WireMask route (int from, int to) const;
    bool setRoute (int from, int to, WireMask mask);
    bool setMonoMode (int cell, rr_input_mode mode);
    bool setRoleInput (int to, int dest, int from, rr_input_mode mode);
    int roleSource (int to, int dest) const; // -1: disconnected, -2: multiple sources
    bool connected (int from, int to) const;
    bool canConnect (int from, int to) const;
    // Why this wire cannot hold, or null when it can; the message names the rule for the caller.
    const char* cableProblem (int from, int to) const;
    WireTable liveRoutes (const std::array<int, kGridCells>& order) const;
    bool onSignalPath (int cell) const;
    int freeSlot() const; // -1 when every slot is in use

    // Edits return false and change nothing when invalid.
    bool place (int cell, int unit, int effect); // into an empty cell, taking a free slot
    bool place (int cell, int unit, int effect, int slot); // into a named slot, as a preset orders
    bool insert (int cell, int unit, int effect); // place, spliced into same-row wires through it
    bool setEffect (int cell, int unit, int effect); // keeps the cell's wires and slot
    bool remove (int cell); // wires its inputs to its outputs; the fixed cells stay
    bool toggleCable (int from, int to);
    bool setBypass (int cell, bool bypass);

    bool isValid() const;
    bool validateAndOrder (std::array<int, kGridCells>& order) const;
    bool operator== (const ChainGraph& other) const;
    bool operator!= (const ChainGraph& other) const { return ! (*this == other); }

    void serialize (std::vector<uint8_t>& out) const;
    // Returns the bytes read, or -1 for data that is not a valid graph.
    int unserialize (const uint8_t* data, std::size_t size);
};
