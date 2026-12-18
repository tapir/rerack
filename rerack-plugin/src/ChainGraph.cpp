#include "ChainGraph.h"

#include "EffectCatalog.h"

namespace
{
// No block count reaches this byte, so a blob that does not start with it is not a graph.
constexpr uint8_t kWireMarker = 0xff;
constexpr uint8_t kLegacyWireVersion = 6;
constexpr uint8_t kWireVersion = 7;
constexpr int kWireBlockBytes = 6; // cell, unit, effect (u16), slot, flags

void putU16 (std::vector<uint8_t>& out, uint16_t value)
{
    out.push_back ((uint8_t) (value & 0xffu));
    out.push_back ((uint8_t) (value >> 8));
}

struct Reader
{
    const uint8_t* data = nullptr;
    std::size_t size = 0;
    int position = 0;

    bool readByte (int& value)
    {
        if ((std::size_t) position >= size)
            return false;

        value = data[position++];
        return true;
    }

    bool readU16 (int& value)
    {
        int low = 0;
        int high = 0;
        if (! readByte (low) || ! readByte (high))
            return false;

        value = low | (high << 8);
        return true;
    }
};

bool validMonoMode (int mode)
{
    return mode == RR_MODE_NONE || mode == RR_MODE_AVERAGE || mode == RR_MODE_LEFT
           || mode == RR_MODE_RIGHT;
}

bool compose (WireMask& result, WireMask in, WireMask out)
{
    for (int dst = 0; dst < 2; ++dst)
    {
        // Two averaged stages can contribute a quarter of a source per path.
        int quarters[2] {};
        for (int via = 0; via < 2; ++via)
            if (out & wireBit (via, dst))
                for (int src = 0; src < 2; ++src)
                    if (in & wireBit (src, via))
                        quarters[src] += (in & wireHalf (via) ? 1 : 2) * (out & wireHalf (dst) ? 1 : 2);

        if (! quarters[0] && ! quarters[1])
            continue;
        if (quarters[0] == 2 && quarters[1] == 2)
        {
            if (result & wirePins (dst)) return false;
            result |= wireLane (dst);
        }
        else
        {
            if (result & wireHalf (dst)) return false;
            for (int src = 0; src < 2; ++src)
                if (quarters[src])
                {
                    if (quarters[src] != 4) return false;
                    result |= wireBit (src, dst);
                }
        }
    }
    return true;
}

bool reaches (const ChainGraph& graph, int start, int goal)
{
    std::bitset<kGridCells> seen;
    std::array<int, kGridCells> stack {};
    int top = 0;
    stack[(std::size_t) top++] = start;
    seen.set ((std::size_t) start);

    while (top > 0)
    {
        const int cell = stack[(std::size_t) --top];
        if (cell == goal)
            return true;

        for (int next = 0; next < kGridCells; ++next)
            if (graph.connected (cell, next) && ! seen.test ((std::size_t) next))
            {
                seen.set ((std::size_t) next);
                stack[(std::size_t) top++] = next;
            }
    }

    return false;
}
} // namespace

ChainGraph ChainGraph::makeDefault()
{
    ChainGraph graph;
    graph.wires[kInputCell][kOutputCell] = kWireStereo;
    return graph;
}

bool ChainGraph::hasEffect (int cell) const
{
    if (cell < 0 || cell >= kGridCells)
        return false;

    const GridBlock& block = cells[(std::size_t) cell];
    return block.unit >= 0 && block.effect >= 0 && block.slot >= 0;
}

bool ChainGraph::occupied (int cell) const
{
    return cell >= 0 && cell < kGridCells && (isFixedCell (cell) || hasEffect (cell));
}

WireMask ChainGraph::route (int from, int to) const
{
    if (from < 0 || from >= kGridCells || to < 0 || to >= kGridCells)
        return 0;
    return wires[(std::size_t) from][(std::size_t) to];
}

bool ChainGraph::setRoute (int from, int to, WireMask mask)
{
    if (! validWireMask (mask) || cableProblem (from, to))
        return false;
    wires[(std::size_t) from][(std::size_t) to] = mask;
    return true;
}

bool ChainGraph::setMonoMode (int cell, rr_input_mode mode)
{
    if (! hasEffect (cell) || ! validMonoMode (mode))
        return false;
    cells[(std::size_t) cell].monoMode = mode;
    return true;
}

int ChainGraph::roleSource (int to, int dest) const
{
    int source = -1;
    for (int from = 0; from < kGridCells; ++from)
        if (route (from, to) & wirePins (dest))
        {
            if (source >= 0) return -2;
            source = from;
        }
    return source;
}

bool ChainGraph::setRoleInput (int to, int dest, int from, rr_input_mode mode)
{
    if (! hasEffect (to) || dest < 0 || dest > 1 || (from == -1 ? mode != RR_MODE_NONE
            : (! rolePins (mode, dest) || ! canConnect (from, to))))
        return false;

    for (int src = 0; src < kGridCells; ++src)
    {
        auto& mask = wires[(std::size_t) src][(std::size_t) to];
        mask = static_cast<WireMask> (mask & ~wireLane (dest));
        if (src == from) mask |= rolePins (mode, dest);
    }
    return true;
}

bool ChainGraph::connected (int from, int to) const
{
    return route (from, to) != 0;
}

bool ChainGraph::canConnect (int from, int to) const
{
    return cableProblem (from, to) == nullptr;
}

WireTable ChainGraph::liveRoutes (const std::array<int, kGridCells>& order) const
{
    // An active effect can crossfeed even when its current settings don't. Only
    // bypass and empty junctions guarantee that the two lanes stay separate.
    std::array<WireMask, kGridCells> fed {}, needed {};
    fed[kInputCell] = kWireAll;
    needed[kOutputCell] = kWireAll;
    for (const int cell : order)
    {
        const auto from = (std::size_t) cell;
        if (hasEffect (cell) && ! cells[from].bypass)
        {
            const auto& block = cells[from];
            if (fed[from] || isGenerator (block.unit, block.effect))
                fed[from] = kWireAll;
        }
        for (std::size_t to = 0; to < kGridCells; ++to)
        {
            const int mask = fed[from] & wires[from][to];
            if (mask & (kWireLL | kWireRL)) fed[to] |= kWireLL | kWireLR;
            if (mask & (kWireLR | kWireRR)) fed[to] |= kWireRL | kWireRR;
        }
    }

    WireTable live {};
    for (auto i = order.rbegin(); i != order.rend(); ++i)
    {
        const auto to = (std::size_t) *i;
        if (needed[to] && hasEffect (*i) && ! cells[to].bypass)
            needed[to] = kWireAll;
        for (std::size_t from = 0; from < kGridCells; ++from)
        {
            const auto mask = (WireMask) (fed[from] & wires[from][to] & needed[to]);
            live[from][to] = mask;
            // A silent lane still supplies the zero half of an average.
            for (int dst = 0; dst < 2; ++dst)
                if ((mask & wirePins (dst)) && (wires[from][to] & wireHalf (dst)))
                    live[from][to] |= wireLane (dst);
            if (mask & (kWireLL | kWireLR)) needed[from] |= kWireLL | kWireRL;
            if (mask & (kWireRL | kWireRR)) needed[from] |= kWireLR | kWireRR;
        }
    }
    return live;
}

bool ChainGraph::onSignalPath (int cell) const
{
    std::array<int, kGridCells> order;
    if (cell < 0 || cell >= kGridCells || ! validateAndOrder (order))
        return false;
    const auto live = liveRoutes (order);
    const auto at = (std::size_t) cell;
    for (std::size_t i = 0; i < kGridCells; ++i)
        if (live[i][at] || live[at][i])
            return true;
    return false;
}

int ChainGraph::freeSlot() const
{
    std::array<bool, kBlockSlots> used {};

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! hasEffect (cell))
            continue;

        const int slot = cells[(std::size_t) cell].slot;
        if (slot < 0 || slot >= kBlockSlots)
            return -1;

        used[(std::size_t) slot] = true;
    }

    for (int slot = 0; slot < kBlockSlots; ++slot)
        if (! used[(std::size_t) slot])
            return slot;

    return -1;
}

bool ChainGraph::place (int cell, int unit, int effect)
{
    return place (cell, unit, effect, freeSlot());
}

bool ChainGraph::place (int cell, int unit, int effect, int slot)
{
    if (cell < 0 || cell >= kGridCells || isFixedCell (cell) || hasEffect (cell)
        || ! validEffect (unit, effect) || slot < 0 || slot >= kBlockSlots)
        return false;

    const GridBlock previous = cells[(std::size_t) cell];
    cells[(std::size_t) cell] = GridBlock { (int8_t) unit, (int16_t) effect, (int8_t) slot };

    if (! isValid())
    {
        cells[(std::size_t) cell] = previous;
        return false;
    }

    return true;
}

bool ChainGraph::insert (int cell, int unit, int effect)
{
    const ChainGraph previous = *this;
    if (! place (cell, unit, effect))
        return false;

    ChainGraph beforeSplice = *this;
    for (int from = 0; from < kGridCells; ++from)
        for (int to = 0; to < kGridCells; ++to)
            if (connected (from, to) && cellRow (from) == cellRow (cell)
                && cellRow (to) == cellRow (cell) && cellCol (from) < cellCol (cell)
                && cellCol (cell) < cellCol (to))
            {
                const auto mask = route (from, to);
                wires[(std::size_t) from][(std::size_t) to] = 0;
                wires[(std::size_t) from][(std::size_t) cell] |= mask;
                auto& out = wires[(std::size_t) cell][(std::size_t) to];
                if (mask & (kWireLL | kWireRL)) out |= kWireLL;
                if (mask & (kWireLR | kWireRR)) out |= kWireRR;
            }

    // Overlapping cables can turn two independent paths into a sum feeding both destinations.
    // Compare with the junction collapsed so wires already ending at this cell count too.
    ChainGraph afterSplice = *this;
    if (! isValid() || ! beforeSplice.remove (cell) || ! afterSplice.remove (cell)
        || beforeSplice != afterSplice)
    {
        *this = previous;
        return false;
    }

    return true;
}

bool ChainGraph::setEffect (int cell, int unit, int effect)
{
    if (! hasEffect (cell) || ! validEffect (unit, effect))
        return false;

    GridBlock& block = cells[(std::size_t) cell];
    const GridBlock previous = block;
    if (block.unit != unit || block.effect != effect)
        block.monoMode = RR_MODE_NONE;
    block.unit = (int8_t) unit;
    block.effect = (int16_t) effect;

    if (! isValid())
    {
        cells[(std::size_t) cell] = previous;
        return false;
    }

    return true;
}

bool ChainGraph::remove (int cell)
{
    if (! hasEffect (cell))
        return false;

    const ChainGraph previous = *this;
    cells[(std::size_t) cell] = GridBlock {};
    const auto at = (std::size_t) cell;
    for (auto& outgoing : wires)
    {
        const auto in = outgoing[at];
        if (! in)
            continue;
        outgoing[at] = 0;
        for (std::size_t to = 0; to < kGridCells; ++to)
            if (wires[at][to] && ! compose (outgoing[to], in, wires[at][to]))
            {
                // A single cable cannot represent every cascaded gain. Keep the empty junction.
                wires = previous.wires;
                return true;
            }
    }
    wires[at] = {};

    if (! isValid())
    {
        *this = previous;
        return false;
    }

    return true;
}

bool ChainGraph::toggleCable (int from, int to)
{
    return setRoute (from, to, connected (from, to) ? 0 : kWireStereo);
}

const char* ChainGraph::cableProblem (int from, int to) const
{
    if (from < 0 || from >= kGridCells)
        return "the wire starts outside the grid";

    if (to < 0 || to >= kGridCells)
        return "the wire ends outside the grid";

    if (from == to)
        return "a wire cannot connect a cell to itself";

    if (isSinkCell (from))
        return "nothing leaves Out";

    if (isSourceCell (to))
        return "nothing feeds In";

    if (reaches (*this, to, from))
        return "the wire would close a loop";

    return nullptr;
}

bool ChainGraph::setBypass (int cell, bool bypass)
{
    if (! hasEffect (cell))
        return false;

    cells[(std::size_t) cell].bypass = bypass;
    return true;
}

bool ChainGraph::isValid() const
{
    std::array<int, kGridCells> order;
    return validateAndOrder (order);
}

bool ChainGraph::validateAndOrder (std::array<int, kGridCells>& order) const
{
    std::array<bool, kBlockSlots> used {};

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        const GridBlock& block = cells[(std::size_t) cell];

        if (! validMonoMode (block.monoMode))
            return false;

        if (! hasEffect (cell))
        {
            if (block.monoMode != RR_MODE_NONE || block.unit >= 0 || block.effect >= 0 || block.slot >= 0 || block.bypass)
                return false;

            continue;
        }

        if (isFixedCell (cell) || ! validEffect (block.unit, block.effect)
            || block.slot >= kBlockSlots || used[(std::size_t) block.slot])
            return false;

        used[(std::size_t) block.slot] = true;
    }

    std::array<int, kGridCells> incoming {};
    int tail = 0;

    for (int from = 0; from < kGridCells; ++from)
        for (int to = 0; to < kGridCells; ++to)
            if (connected (from, to))
            {
                if (from == to || isSinkCell (from) || isSourceCell (to) || ! validWireMask (route (from, to)))
                    return false;

                ++incoming[(std::size_t) to];
            }

    for (int cell = 0; cell < kGridCells; ++cell)
        if (incoming[(std::size_t) cell] == 0)
            order[(std::size_t) tail++] = cell;

    for (int head = 0; head < tail; ++head)
    {
        const int from = order[(std::size_t) head];
        for (int to = 0; to < kGridCells; ++to)
            if (connected (from, to) && --incoming[(std::size_t) to] == 0)
                order[(std::size_t) tail++] = to;
    }

    return tail == kGridCells;
}

bool ChainGraph::operator== (const ChainGraph& other) const
{
    for (std::size_t cell = 0; cell < (std::size_t) kGridCells; ++cell)
    {
        const GridBlock& left = cells[cell];
        const GridBlock& right = other.cells[cell];
        if (left.unit != right.unit || left.effect != right.effect || left.slot != right.slot
            || left.bypass != right.bypass || left.monoMode != right.monoMode)
            return false;
    }

    return wires == other.wires;
}

void ChainGraph::serialize (std::vector<uint8_t>& out) const
{
    out.clear();

    int blockCount = 0;
    int wireCount = 0;
    bool extended = false;
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        blockCount += hasEffect (cell) ? 1 : 0;
        extended |= cells[(std::size_t) cell].monoMode != RR_MODE_NONE;
        for (const auto mask : wires[(std::size_t) cell])
        {
            wireCount += mask != 0;
            extended |= mask > kWireAll;
        }
    }

    out.reserve ((std::size_t) (3 + kWireBlockBytes * blockCount + 2 + 3 * wireCount));
    out.push_back (kWireMarker);
    out.push_back (extended ? kWireVersion : kLegacyWireVersion);
    out.push_back ((uint8_t) blockCount);

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! hasEffect (cell))
            continue;

        const GridBlock& block = cells[(std::size_t) cell];
        out.push_back ((uint8_t) cell);
        out.push_back ((uint8_t) block.unit);
        putU16 (out, (uint16_t) block.effect);
        out.push_back ((uint8_t) block.slot);
        out.push_back (static_cast<uint8_t> (block.monoMode | (block.bypass ? 1 : 0)));
    }

    putU16 (out, (uint16_t) wireCount);

    for (int from = 0; from < kGridCells; ++from)
        for (int to = 0; to < kGridCells; ++to)
        {
            if (! connected (from, to))
                continue;

            out.push_back ((uint8_t) from);
            out.push_back ((uint8_t) to);
            out.push_back (route (from, to));
        }
}

int ChainGraph::unserialize (const uint8_t* data, std::size_t size)
{
    if (data == nullptr)
        return -1;

    Reader reader { data, size };

    int marker = 0;
    int version = 0;
    int blockCount = 0;
    if (! reader.readByte (marker) || marker != kWireMarker || ! reader.readByte (version)
        || (version != kWireVersion && version != kLegacyWireVersion)
        || ! reader.readByte (blockCount)
        || blockCount > kBlockSlots)
        return -1;

    ChainGraph graph;
    std::array<bool, kGridCells> seen {};

    for (int i = 0; i < blockCount; ++i)
    {
        int cell = 0;
        int unit = 0;
        int effect = 0;
        int slot = 0;
        int flags = 0;
        if (! reader.readByte (cell) || ! reader.readByte (unit) || ! reader.readU16 (effect)
            || ! reader.readByte (slot) || ! reader.readByte (flags) || cell >= kGridCells
            || seen[(std::size_t) cell] || ! validEffect (unit, effect)
            || slot >= kBlockSlots || (version == kLegacyWireVersion && flags > 1)
            || ! validMonoMode (flags & ~1))
            return -1;

        seen[(std::size_t) cell] = true;
        graph.cells[(std::size_t) cell] =
            GridBlock { (int8_t) unit, (int16_t) effect, (int8_t) slot, (flags & 1) != 0,
                        static_cast<rr_input_mode> (flags & ~1) };
    }

    int wireCount = 0;
    if (! reader.readU16 (wireCount) || wireCount > kGridCells * kGridCells)
        return -1;

    for (int i = 0; i < wireCount; ++i)
    {
        int from = 0;
        int to = 0;
        int mask = 0;
        if (! reader.readByte (from) || ! reader.readByte (to) || ! reader.readByte (mask)
            || mask <= 0 || (version == kLegacyWireVersion && mask > kWireAll) || from >= kGridCells
            || to >= kGridCells || graph.connected (from, to))
            return -1;

        graph.wires[(std::size_t) from][(std::size_t) to] = (WireMask) mask;
    }

    if (! graph.isValid())
        return -1;

    *this = graph;
    return reader.position;
}
