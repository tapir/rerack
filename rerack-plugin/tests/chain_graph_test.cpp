#include "ChainGraph.h"
#include "EffectCatalog.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
int failures = 0;

void check (bool condition, const char* label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label);
        ++failures;
    }
}

int unitWithEffect (int effect, int excludeA = -1, int excludeB = -1, int excludeC = -1)
{
    for (int unit = 0; unit < kUnitCount; ++unit)
        if (unit != excludeA && unit != excludeB && unit != excludeC
            && effect < getEffectCount (unit))
            return unit;

    return -1;
}

int unitWithOtherRate (int unit)
{
    const double rate = getUnitDeviceRate (unit, 48000.0);
    for (int candidate = 0; candidate < kUnitCount; ++candidate)
        if (candidate != unit && getEffectCount (candidate) > 0
            && getUnitDeviceRate (candidate, 48000.0) != rate)
            return candidate;

    return -1;
}

bool contains (const char* text, const char* part)
{
    return text != nullptr && std::strstr (text, part) != nullptr;
}

void testEdits()
{
    ChainGraph graph = ChainGraph::makeDefault();
    check (graph.isValid(), "the default graph is valid");
    check (graph.connected (kInputCell, kOutputCell), "the default graph wires In to Out");
    check (! graph.hasEffect (kInputCell) && graph.occupied (kInputCell),
           "In holds no effect but is occupied");
    check (graph.occupied (kOutputCell), "every fixed cell is occupied");
    check (graph.freeSlot() == 0, "the default graph leaves every slot free");

    const int first = cellIndex (1, 1);
    const int second = cellIndex (2, 3);
    const int unit = unitWithEffect (1);
    const int otherUnit = unitWithEffect (0, unit);
    const int changedUnit = unitWithEffect (3, unit);

    check (! graph.place (kInputCell, unit, 0), "In takes no effect");
    check (! graph.place (kOutputCell, unit, 0), "Out takes no effect");
    check (! graph.place (first, kUnitCount, 0), "an invalid unit is rejected");
    check (! graph.place (first, unit, getEffectCount (unit)),
           "an invalid effect is rejected");
    check (graph.place (first, unit, 1), "a block is placed");
    check (graph.hasEffect (first) && graph.cells[(std::size_t) first].slot == 0,
           "the first block takes the first slot");
    check (! graph.place (first, unit, 2), "a cell takes one block");

    check (graph.place (second, otherUnit, 0), "a second block is placed");
    check (graph.cells[(std::size_t) second].slot == 1, "the second block takes the next slot");
    check (graph.freeSlot() == 2, "the used slots are skipped");

    check (! graph.place (second, unit, 0, 2), "a used slot is rejected");
    check (graph.place (cellIndex (3, 9), unit, 0, 7), "a block takes a named slot");
    check (graph.cells[(std::size_t) cellIndex (3, 9)].slot == 7, "the slot is the named one");
    check (graph.freeSlot() == 2, "the gap below the named slot is still free");

    check (! graph.setEffect (kInputCell, unit, 0), "In has no effect to change");
    check (graph.setEffect (first, changedUnit, 3), "an effect changes in place");
    check (graph.cells[(std::size_t) first].unit == changedUnit
               && graph.cells[(std::size_t) first].slot == 0,
           "the change keeps the slot");

    check (! graph.remove (kInputCell), "In cannot be removed");
    check (! graph.remove (kOutputCell), "Out cannot be removed");
    check (graph.remove (second), "a block is removed");
    check (! graph.hasEffect (second) && graph.freeSlot() == 1, "the slot is released");
    check (! graph.remove (second), "an empty cell cannot be removed again");

    ChainGraph every;
    check (every.place (cellIndex (2, 0), unit, 0)
               && every.place (cellIndex (2, kGridCols - 1), unit, 1),
           "C1 and C10 hold a block like every other cell");
}

void testConnections()
{
    ChainGraph graph = ChainGraph::makeDefault();
    const int first = cellIndex (1, 1);
    const int later = cellIndex (3, 4);

    check (graph.toggleCable (kInputCell, first), "a wire to a later column is made");
    check (graph.connected (kInputCell, first), "the wire reads back");
    check (! graph.connected (first, kInputCell), "a wire is directed");
    check (graph.canConnect (kInputCell, first) && graph.cableProblem (kInputCell, first) == nullptr,
           "an allowed wire has no problem");
    check (graph.toggleCable (kInputCell, first), "the same wire toggles off");
    check (! graph.connected (kInputCell, first), "the wire is gone");

    check (! graph.canConnect (first, first), "a cell cannot wire to itself");
    check (contains (graph.cableProblem (first, first), "itself"),
           "the self wire problem names itself");
    check (! graph.toggleCable (first, first) && ! graph.connected (first, first),
           "a self wire changes nothing");
    check (! graph.canConnect (-1, kOutputCell) && ! graph.canConnect (kInputCell, kGridCells),
           "a cell outside the grid cannot wire");
    check (graph.cableProblem (-1, kOutputCell) != nullptr
               && graph.cableProblem (kInputCell, kGridCells) != nullptr,
           "an out of grid wire names its problem");
    check (! graph.canConnect (first, kInputCell), "nothing feeds In");
    check (contains (graph.cableProblem (first, kInputCell), "In"),
           "the wire into In problem names In");
    check (! graph.canConnect (kOutputCell, first), "nothing leaves Out");
    check (contains (graph.cableProblem (kOutputCell, first), "Out"),
           "the wire out of Out problem names Out");
    check (graph.canConnect (cellIndex (1, 2), first) && graph.canConnect (cellIndex (3, 1), first),
           "an acyclic wire back to an earlier block is allowed");
    check (graph.cableProblem (cellIndex (1, 2), first) == nullptr
               && graph.cableProblem (cellIndex (3, 1), first) == nullptr,
           "backward wires report no problem");
    check (graph.canConnect (cellIndex (1, 2), cellIndex (2, 2)),
           "a wire to a same-column block is allowed");

    check (graph.canConnect (first, later) && graph.toggleCable (first, later),
           "a wire between two free cells is allowed");
    check (graph.isValid(), "a wire through free cells keeps the graph valid");
    check (! graph.onSignalPath (first) && ! graph.onSignalPath (later),
           "disconnected wires stay off the signal path");

    check (graph.toggleCable (kInputCell, kOutputCell), "the default wire toggles off");
    check (! graph.connected (kInputCell, kOutputCell), "In no longer reaches Out");
    check (graph.isValid(), "an unwired Out is still a valid graph");
}

void testBranchesAndSums()
{
    ChainGraph graph;
    const int split = cellIndex (1, 1);
    const int left = cellIndex (2, 1);
    const int right = cellIndex (3, 1);
    const int join = cellIndex (2, 5);
    const int unit = unitWithEffect (0);
    graph.place (split, unit, 0);
    graph.place (left, unit, 0);
    graph.place (right, unit, 0);
    graph.place (join, unit, 0);

    check (graph.toggleCable (kInputCell, split), "In feeds a branch point");
    check (graph.toggleCable (split, left) && graph.toggleCable (split, right),
           "one block feeds two branches");
    check (graph.toggleCable (left, join) && graph.toggleCable (right, join),
           "two branches sum into one block");
    check (graph.toggleCable (join, kOutputCell), "the sum feeds Out");
    check (graph.isValid(), "a fan out and fan in graph is valid");
    check (graph.onSignalPath (split) && graph.onSignalPath (left) && graph.onSignalPath (right)
               && graph.onSignalPath (join),
           "both branches and the sum are on the signal path");
    check (graph.onSignalPath (kInputCell) && graph.onSignalPath (kOutputCell),
           "In and Out are on the signal path");

    check (graph.toggleCable (split, left) && ! graph.connected (split, left)
               && graph.onSignalPath (right) && ! graph.onSignalPath (left),
           "removing one branch keeps the other branch on the path");
}

void testCycles()
{
    ChainGraph graph;
    const int first = cellIndex (1, 1);
    const int second = cellIndex (1, 2);
    const int unit = unitWithEffect (1);
    graph.place (first, unit, 0);
    graph.place (second, unit, 1);
    graph.toggleCable (kInputCell, first);
    graph.toggleCable (first, second);
    graph.toggleCable (second, kOutputCell);

    check (graph.canConnect (first, second), "the existing forward wire is connectable");
    check (! graph.canConnect (second, first), "closing a two block loop is refused");
    check (contains (graph.cableProblem (second, first), "loop"),
           "the cycle problem names the loop");
    check (! graph.toggleCable (second, first), "the loop is rejected");
    check (! graph.connected (second, first), "the rejected loop changed nothing");
    check (graph.isValid(), "the graph without the loop is valid");

    ChainGraph longer;
    const int a = cellIndex (1, 1);
    const int b = cellIndex (2, 1);
    const int c = cellIndex (3, 1);
    const int otherUnit = unitWithOtherRate (unit);
    longer.place (a, unit, 0);
    longer.place (b, otherUnit, 0);
    longer.place (c, unit, 1);
    longer.toggleCable (kInputCell, a);
    longer.toggleCable (a, b);
    longer.toggleCable (b, c);
    longer.toggleCable (c, kOutputCell);
    check (! longer.toggleCable (c, a), "a longer loop is rejected across device rates");
    check (contains (longer.cableProblem (c, a), "loop"),
           "the longer loop problem names the loop");
    check (longer.isValid(), "the graph without the longer loop stays valid");

    ChainGraph acyclic;
    acyclic.place (first, unit, 1);
    acyclic.place (second, unit, 0);
    check (acyclic.toggleCable (second, first), "a backward wire without a path back is allowed");
    check (acyclic.toggleCable (kInputCell, second), "a forward wire feeding it is allowed");
    check (acyclic.toggleCable (first, kOutputCell), "a forward wire leaving it is allowed");
    check (acyclic.isValid() && acyclic.onSignalPath (second) && acyclic.onSignalPath (first),
           "an acyclic backward path is valid and on the signal path");
    check (! acyclic.toggleCable (first, second),
           "closing the backward wire into a loop is rejected");
    check (acyclic.isValid(), "the rejected backward loop changed nothing");

    ChainGraph separate;
    const int x = cellIndex (2, 2);
    const int y = cellIndex (2, 7);
    check (separate.toggleCable (x, y), "two empty cells take a wire");
    check (! separate.toggleCable (y, x), "a disconnected loop is rejected");
    check (separate.isValid(), "the disconnected wire remains valid");

    ChainGraph mixed;
    mixed.place (first, unit, 0);
    mixed.toggleCable (first, x);
    mixed.toggleCable (x, y);
    check (! mixed.toggleCable (y, first), "a loop through empty cells is rejected");
    check (mixed.isValid(), "the graph without that loop is valid");

    ChainGraph hand;
    hand.place (a, unit, 0);
    hand.place (b, unit, 1);
    hand.wires[(std::size_t) a][(std::size_t) b] = kWireStereo;
    hand.wires[(std::size_t) b][(std::size_t) a] = kWireStereo;
    check (! hand.isValid(), "a hand set two block loop is invalid");

    ChainGraph handLong;
    handLong.place (a, unit, 0);
    handLong.place (b, unit, 1);
    handLong.place (c, unit, 1);
    handLong.wires[(std::size_t) a][(std::size_t) b] = kWireStereo;
    handLong.wires[(std::size_t) b][(std::size_t) c] = kWireStereo;
    handLong.wires[(std::size_t) c][(std::size_t) a] = kWireStereo;
    check (! handLong.isValid(), "a hand set longer loop is invalid");

    ChainGraph handDisconnected;
    handDisconnected.wires[(std::size_t) x][(std::size_t) y] = kWireStereo;
    handDisconnected.wires[(std::size_t) y][(std::size_t) x] = kWireStereo;
    check (! handDisconnected.isValid(), "a hand set disconnected loop is invalid");

    ChainGraph handSelf;
    handSelf.wires[(std::size_t) x][(std::size_t) x] = kWireStereo;
    check (! handSelf.isValid(), "a hand set self wire is invalid");
}

void testRemoveWires()
{
    ChainGraph graph;
    const int first = cellIndex (0, 1);
    const int second = cellIndex (2, 2);
    const int firstUnit = unitWithEffect (0);
    const int secondUnit = unitWithEffect (0, firstUnit);
    graph.place (first, firstUnit, 0);
    graph.place (second, secondUnit, 0);
    graph.toggleCable (kInputCell, first);
    graph.toggleCable (first, second);
    graph.toggleCable (second, kOutputCell);

    check (graph.remove (first), "a wired block is removed");
    check (! graph.connected (kInputCell, first) && ! graph.connected (first, second),
           "its wires go with it");
    check (graph.connected (kInputCell, second), "its input is wired to its output");
    check (graph.connected (second, kOutputCell), "the other blocks keep their wires");
    check (graph.isValid(), "the graph stays valid after a removal");

    ChainGraph fan;
    const int inA = cellIndex (2, 2);
    const int inB = cellIndex (3, 2);
    const int hub = cellIndex (2, 5);
    const int outA = cellIndex (2, 8);
    const int outB = cellIndex (1, 5);
    const int unit = unitWithEffect (0);
    fan.place (inA, unit, 0);
    fan.place (inB, unit, 0);
    fan.place (hub, unit, 0);
    fan.place (outA, unit, 0);
    fan.place (outB, unit, 0);
    fan.toggleCable (kInputCell, inA);
    fan.toggleCable (kInputCell, inB);
    fan.toggleCable (inA, hub);
    fan.toggleCable (inB, hub);
    fan.toggleCable (hub, outA);
    fan.toggleCable (hub, outB);
    fan.toggleCable (outA, kOutputCell);
    fan.toggleCable (outB, kOutputCell);
    fan.toggleCable (inA, outB);
    check (fan.isValid(), "the fan graph with a direct bypass is valid");

    check (fan.remove (hub), "a summing block is removed");
    check (! graph.connected (inA, hub) && ! graph.connected (inB, hub)
               && ! graph.connected (hub, outA) && ! graph.connected (hub, outB),
           "all wires touching the removed block are gone");
    check (fan.connected (inA, outA) && fan.connected (inA, outB)
               && fan.connected (inB, outA) && fan.connected (inB, outB),
           "every input is spliced to every output");
    check (fan.isValid(), "the spliced fan graph is valid");
    check (fan.toggleCable (inA, outB) && ! fan.connected (inA, outB),
           "a duplicate endpoint coalesced into one wire");

    const int lone = cellIndex (1, 4);
    ChainGraph single;
    check (single.place (lone, unit, 0) && single.remove (lone) && ! single.hasEffect (lone),
           "a block with no wires removes cleanly");
    check (! single.remove (lone), "an empty cell cannot be removed again");
}

void testSplice()
{
    ChainGraph graph = ChainGraph::makeDefault();
    const int middle = cellIndex (1, 3);
    const int other = cellIndex (2, 3);
    const int unit = unitWithEffect (0);
    const int otherUnit = unitWithEffect (0, unit);

    check (graph.place (other, otherUnit, 0) && ! graph.onSignalPath (other),
           "a block off the wire's row stays off the signal path");
    const ChainGraph before = graph;
    check (graph.insert (middle, unit, 0), "a block is inserted on the In to Out wire");
    check (graph.connected (kInputCell, middle) && graph.connected (middle, kOutputCell)
               && ! graph.connected (kInputCell, kOutputCell),
           "the block is spliced into the wire");
    check (graph.onSignalPath (middle) && graph.onSignalPath (kInputCell),
           "the block is on the signal path");
    check (graph.remove (middle) && graph == before,
           "removing it restores the wire and the rest of the graph");

    ChainGraph patched;
    const int start = cellIndex (1, 1);
    const int end = cellIndex (1, 6);
    const int mid = cellIndex (1, 3);
    patched.place (start, unit, 0);
    patched.place (end, unit, 1);
    patched.toggleCable (start, end);
    patched.toggleCable (start, mid);
    check (patched.insert (mid, unit, 0), "a block inserts into a crossing wire with one half present");
    check (! patched.connected (start, end) && patched.connected (start, mid)
               && patched.connected (mid, end),
           "the crossing wire is replaced and the existing half coalesces");
    check (patched.isValid(), "the coalesced splice is valid");

    ChainGraph shared;
    const int source = cellIndex (1, 1);
    const int middle2 = cellIndex (1, 4);
    shared.toggleCable (kInputCell, kOutputCell);
    shared.place (source, unit, 0);
    shared.toggleCable (kInputCell, source);
    shared.toggleCable (source, kOutputCell);
    check (shared.insert (middle2, unit, 0), "a block joins two wires crossing the same cell");
    check (! shared.connected (kInputCell, kOutputCell) && ! shared.connected (source, kOutputCell)
               && shared.connected (kInputCell, middle2) && shared.connected (source, middle2)
               && shared.connected (middle2, kOutputCell),
           "both crossing wires splice and the shared output coalesces");
    check (shared.isValid() && shared.onSignalPath (source) && shared.onSignalPath (middle2),
           "the shared splice is valid and on the signal path");

    ChainGraph untouched;
    const int a = cellIndex (2, 2);
    const int b = cellIndex (2, 6);
    const int crossing = cellIndex (2, 4);
    const int differentRow = cellIndex (3, 4);
    untouched.toggleCable (a, b);
    untouched.toggleCable (a, differentRow);
    untouched.toggleCable (b, differentRow);
    check (untouched.insert (crossing, unit, 0), "a block inserts on a non-fixed row");
    check (! untouched.connected (a, b) && untouched.connected (a, crossing)
               && untouched.connected (crossing, b),
           "the same-row crossing wire is spliced");
    check (untouched.connected (a, differentRow) && untouched.connected (b, differentRow),
           "wires off the row are untouched");
    check (untouched.isValid(), "the non-fixed row splice is valid");

    ChainGraph independent;
    independent.setRoute (kInputCell, end, kWireLL);
    independent.setRoute (source, kOutputCell, kWireRL);
    const auto separate = independent;
    check (! independent.insert (middle2, unit, 0) && independent == separate,
           "splicing must not send both independent sources to both destinations");
    auto split = separate;
    split.setRoute (source, kOutputCell, kWireRR);
    const auto splitBefore = split;
    check (split.insert (middle2, unit, 0) && split.remove (middle2) && split == splitBefore,
           "overlaps on separate destination lanes remain independent");

    ChainGraph rollback;
    const int loopStart = cellIndex (1, 1);
    const int loopMid = cellIndex (1, 3);
    const int loopEnd = cellIndex (1, 6);
    rollback.toggleCable (loopStart, loopEnd);
    rollback.toggleCable (loopMid, loopStart);
    const ChainGraph rollbackBefore = rollback;
    check (! rollback.insert (loopMid, unit, 0) && rollback == rollbackBefore,
           "an insertion that would close a loop is rejected without changes");
    check (rollback.isValid(), "the rejected insertion leaves a valid graph");
}

void testPins()
{
    const int unit = unitWithEffect (0);
    const int middle = cellIndex (1, 3);
    for (WireMask mask = 1; mask <= kWireAverage; ++mask)
    {
        if (! validWireMask (mask))
            continue;
        ChainGraph graph;
        check (graph.setRoute (kInputCell, kOutputCell, mask), "each bundle can be connected");
        const auto before = graph;
        check (graph.insert (middle, unit, 0) && graph.route (kInputCell, middle) == mask,
               "an inserted block receives the destination lanes");
        check (graph.remove (middle) && graph == before, "inserting and removing preserves pin pairs");
    }
    ChainGraph graph;
    graph.place (middle, unit, 0);
    graph.setRoute (kInputCell, middle, kWireLR);
    graph.setRoute (middle, kOutputCell, kWireRL);
    check (graph.remove (middle) && graph.route (kInputCell, kOutputCell) == kWireLL,
           "removal composes crossing wires");
    const auto before = graph;
    check (! graph.setRoute (kInputCell, kOutputCell, 16) && graph == before,
           "invalid channel bits leave the patch untouched");
}

void testSignalPath()
{
    ChainGraph graph;
    const int main = cellIndex (1, 1);
    const int later = cellIndex (2, 4);
    const int stranded = cellIndex (3, 5);
    const int unit = unitWithEffect (2);
    graph.place (main, unit, 0);
    graph.place (later, unit, 1);
    graph.place (stranded, unit, 2);
    graph.toggleCable (kInputCell, main);
    graph.toggleCable (main, later);
    graph.toggleCable (later, kOutputCell);

    check (graph.onSignalPath (main), "a block between In and Out is on the path");
    check (graph.onSignalPath (later), "the block behind it is on the path too");
    check (! graph.onSignalPath (stranded), "an unwired block is off the path");
    check (graph.onSignalPath (kInputCell) && graph.onSignalPath (kOutputCell),
           "In and Out are on the path");

    graph.toggleCable (kInputCell, stranded);
    check (! graph.onSignalPath (stranded), "a wire into a dead end keeps the block off the path");
    const int junction = cellIndex (0, 3);
    check (graph.toggleCable (stranded, junction) && graph.toggleCable (junction, later)
               && graph.onSignalPath (stranded) && graph.onSignalPath (junction),
           "a route through an empty junction lights its upstream block");
}

void testFullGrid()
{
    ChainGraph graph;
    int placed = 0;
    const int unit = unitWithEffect (0);

    for (int cell = 0; cell < kGridCells && graph.freeSlot() >= 0; ++cell)
        if (graph.place (cell, unit, 0))
            ++placed;

    check (placed == kBlockSlots, "every slot can hold a block");
    check (graph.freeSlot() < 0, "a full grid has no free slot");
    check (graph.isValid(), "a full grid is valid");

    int empty = 0;
    for (int cell = 0; cell < kGridCells; ++cell)
        empty += graph.hasEffect (cell) ? 0 : 1;

    check (empty == kGridCells - kBlockSlots, "two cells stay free when every slot is taken");
    check (! graph.place (cellIndex (3, 8), unit, 0),
           "a free cell is refused a block when the slots are gone");
}

void testValidation()
{
    ChainGraph graph;
    const int first = cellIndex (1, 1);

    graph.cells[(std::size_t) first] = GridBlock { 0, 0, 0 };
    graph.cells[(std::size_t) kInputCell] = GridBlock { 0, 0, 1 };
    check (! graph.isValid(), "In cannot hold a block");

    graph = ChainGraph {};
    graph.cells[(std::size_t) first] = GridBlock { 0, 0, 0 };
    graph.cells[(std::size_t) cellIndex (1, 2)] = GridBlock { 0, 1, 0 };
    check (! graph.isValid(), "two blocks cannot share a slot");

    graph = ChainGraph {};
    graph.cells[(std::size_t) first] = GridBlock { 0, 0, kBlockSlots };
    check (! graph.isValid(), "a slot outside the bank is invalid");

    graph = ChainGraph {};
    graph.cells[(std::size_t) first] = GridBlock { 0, 0, -1 };
    check (! graph.isValid(), "a half filled block is invalid");

    graph = ChainGraph {};
    graph.cells[(std::size_t) first] = GridBlock { kUnitCount, 0, 0 };
    check (! graph.isValid(), "an unknown unit is invalid");

    graph = ChainGraph {};
    graph.cells[(std::size_t) first] = GridBlock { 0, (int16_t) getEffectCount (0), 0 };
    check (! graph.isValid(), "an unknown effect is invalid");

    graph = ChainGraph {};
    graph.cells[(std::size_t) first] = GridBlock { 0, 0, 0 };
    graph.cells[(std::size_t) first].bypass = true;
    check (graph.isValid(), "a bypassed block is valid");

    graph = ChainGraph {};
    graph.cells[(std::size_t) first].bypass = true;
    check (! graph.isValid(), "an empty cell cannot be bypassed");

    graph = ChainGraph {};
    graph.wires[(std::size_t) kOutputCell][(std::size_t) kInputCell] = kWireStereo;
    check (! graph.isValid(), "a wire out of Out is invalid");

    graph = ChainGraph {};
    graph.wires[(std::size_t) first][(std::size_t) first] = kWireStereo;
    check (! graph.isValid(), "a self wire is invalid");

    graph = ChainGraph {};
    graph.wires[(std::size_t) first][(std::size_t) kInputCell] = kWireStereo;
    check (! graph.isValid(), "a wire into In is invalid");

    graph = ChainGraph {};
    graph.wires[(std::size_t) cellIndex (1, 5)][(std::size_t) first] = kWireStereo;
    check (graph.isValid(), "an acyclic backward wire is valid");

    graph = ChainGraph {};
    graph.wires[(std::size_t) kInputCell][(std::size_t) first] = kWireStereo;
    graph.wires[(std::size_t) first][(std::size_t) kOutputCell] = kWireStereo;
    check (graph.isValid(), "wiring through an empty cell is valid");
}

void testBypass()
{
    ChainGraph graph;
    const int cell = cellIndex (1, 2);
    const int unit = unitWithEffect (0);
    graph.place (cell, unit, 0);

    check (! graph.setBypass (kInputCell, true), "a fixed cell cannot be bypassed");
    check (! graph.setBypass (cellIndex (0, 0), true), "an empty cell cannot be bypassed");
    check (graph.setBypass (cell, true), "a block is bypassed");
    check (graph.cells[(std::size_t) cell].bypass, "the bypass reads back");
    check (graph.isValid(), "a bypassed block keeps the graph valid");
    check (graph.setBypass (cell, false), "the bypass is turned off again");
    check (! graph.cells[(std::size_t) cell].bypass, "the block runs again");
}

void testSerialization()
{
    ChainGraph graph = ChainGraph::makeDefault();
    const int first = cellIndex (1, 1);
    const int second = cellIndex (2, 5);
    const int branch = cellIndex (3, 2);
    const int empty = cellIndex (3, 3);
    const int back = cellIndex (2, 1);
    const int firstUnit = unitWithEffect (5);
    const int secondUnit = unitWithEffect (6, firstUnit);
    const int branchUnit = unitWithEffect (0, firstUnit, secondUnit);
    graph.place (first, firstUnit, 5);
    graph.place (second, secondUnit, 6);
    graph.place (branch, branchUnit, 0);
    graph.toggleCable (kInputCell, first);
    graph.toggleCable (first, second);
    graph.toggleCable (first, branch);
    graph.toggleCable (second, kOutputCell);
    graph.toggleCable (branch, kOutputCell);
    graph.setBypass (branch, true);
    graph.toggleCable (second, empty);
    graph.toggleCable (branch, back);

    check (graph.isValid(), "the saved graph is valid");

    std::vector<uint8_t> bytes;
    graph.serialize (bytes);
    check (! bytes.empty(), "the graph serializes");
    check (bytes[0] == 0xff && bytes[1] == 6, "the blob names its fresh version");
    const std::size_t countOffset = (std::size_t) (3 + 6 * 3);
    const int wireCount = (int) (bytes[countOffset] | (bytes[countOffset + 1] << 8));
    check (wireCount == 8, "the blob stores one endpoint per unique wire");

    ChainGraph restored;
    const int read = restored.unserialize (bytes.data(), bytes.size());
    check (read == (int) bytes.size(), "the whole blob is read");
    check (restored.isValid(), "the restored graph is valid");
    check (restored == graph, "the restored graph matches the saved one");
    check (restored.cells[(std::size_t) branch].bypass, "the bypass survives the blob");
    check (restored.connected (kInputCell, first) && restored.connected (first, branch)
               && restored.connected (branch, back) && restored.connected (second, empty),
           "wires including backward and empty cell wires survive");

    std::vector<uint8_t> again;
    restored.serialize (again);
    check (again == bytes, "a second round trip is identical");

    check (! restored.toggleCable (kOutputCell, kInputCell),
           "a restored graph still rejects wires out of Out");
    check (! restored.toggleCable (back, kInputCell),
           "a restored graph still rejects wires into In");

    ChainGraph emptyGraph;
    emptyGraph.serialize (bytes);
    check (ChainGraph {}.unserialize (bytes.data(), bytes.size()) == (int) bytes.size(),
           "an empty graph round trips");
}

void testDeviceIndices()
{
    const int cell = cellIndex (1, 1);
    for (int unit = 0; unit < kUnitCount; ++unit)
    {
        const auto& device = getDevice (unit);
        for (int id = 0; id < device.effectCount; ++id)
        {
            const std::string_view key = device.effects[id].key;
            const int effect = findEffect (unit, key);
            const std::vector<uint8_t> bytes { 0xff, 6, 1, (uint8_t) cell, (uint8_t) unit,
                                               (uint8_t) id, (uint8_t) (id >> 8), 0, 0, 0, 0 };
            auto graph = ChainGraph::makeDefault();
            const int read = graph.unserialize (bytes.data(), bytes.size());
            if (key == "dp4_vocoder" || key == "dp4_ring_modulator" || key == "dp4_keyed_expander"
                || key == "dp4_ducker_gate" || key == "dp4_sine_noise_gen" || key == "dp4_no_effect"
                || key == "h35k_vocoder")
            {
                check (effect < 0 && read < 0 && graph == ChainGraph::makeDefault(),
                       "a removed key or saved index cannot recall another effect");
                continue;
            }
            check (read == (int) bytes.size() && graph.cells[cell].effect == effect
                       && &getEffectInfo (unit, effect) == &device.effects[id],
                   "each saved device index restores the original effect");
            std::vector<uint8_t> saved;
            graph.serialize (saved);
            check (saved == bytes, "the device index is preserved on save");
        }
    }
}

void testUnserializeRejects()
{
    std::vector<uint8_t> bytes;
    ChainGraph sentinel;
    const int cell = cellIndex (1, 2);
    sentinel.place (cell, unitWithEffect (0), 0);
    sentinel.toggleCable (kInputCell, cell);

    const auto rejected = [&bytes, &sentinel] (const char* label) {
        const ChainGraph before = sentinel;
        check (sentinel.unserialize (bytes.data(), bytes.size()) < 0, label);
        check (sentinel == before, "the rejected blob left the graph unchanged");
    };

    bytes = { 1, (uint8_t) cellIndex (1, 1), 0, 0, 0, 0, 2, 0 };
    rejected ("a blob from the old 4 x 8 grid is rejected");

    bytes = { 0xff };
    rejected ("a truncated header is rejected");

    bytes = { 0xff, 5 };
    rejected ("an old cable blob version is rejected");

    bytes = { 0xff, 7 };
    rejected ("an unknown blob version is rejected");

    bytes = { 0xff, 6, (uint8_t) (kBlockSlots + 1) };
    rejected ("more blocks than slots are rejected");

    bytes = { 0xff, 6, 1, (uint8_t) cellIndex (1, 1), 0, 0 };
    rejected ("a truncated block list is rejected");

    bytes = { 0xff, 6, 2,
              (uint8_t) cellIndex (1, 1), 0, 0, 0, 0, 0,
              (uint8_t) cellIndex (1, 2), 0, 1, 0, 0, 0,
              0, 0 };
    rejected ("a slot collision is rejected");

    bytes = { 0xff, 6, 2,
              (uint8_t) cellIndex (1, 1), 0, 0, 0, 0, 0,
              (uint8_t) cellIndex (1, 1), 0, 1, 0, 0, 0,
              0, 0 };
    rejected ("two blocks in one cell are rejected");

    bytes = { 0xff, 6, 1, (uint8_t) kInputCell, 0, 0, 0, 0, 0, 0, 0 };
    rejected ("a block in a fixed cell is rejected");

    bytes = { 0xff, 6, 1, (uint8_t) cellIndex (1, 1), (uint8_t) kUnitCount, 0, 0, 0, 0, 0, 0 };
    rejected ("a block with an unknown unit is rejected");

    bytes = { 0xff, 6, 1, (uint8_t) cellIndex (1, 1), 0, 0xff, 0xff, 0, 0, 0, 0 };
    rejected ("a block with an unknown effect is rejected");

    bytes = { 0xff, 6, 1, (uint8_t) cellIndex (1, 1), 0, 0, 0, (uint8_t) kBlockSlots, 0, 0, 0 };
    rejected ("a block with an out of range slot is rejected");

    bytes = { 0xff, 6, 1, (uint8_t) cellIndex (1, 1), 0, 0, 0, 0, 2, 0, 0 };
    rejected ("an unknown bypass flag is rejected");

    bytes = { 0xff, 6, 1, (uint8_t) cellIndex (1, 1), 0, 0, 0, 0, 0 };
    rejected ("a truncated wire count is rejected");

    bytes = { 0xff, 6, 0, (uint8_t) ((kGridCells * kGridCells + 1) & 0xff),
              (uint8_t) ((kGridCells * kGridCells + 1) >> 8) };
    rejected ("more wires than cell pairs are rejected");

    bytes = { 0xff, 6, 0, 1, 0, (uint8_t) kInputCell };
    rejected ("a truncated wire list is rejected");

    bytes = { 0xff, 6, 0, 1, 0, (uint8_t) kGridCells, 0, kWireStereo };
    rejected ("a wire starting outside the grid is rejected");

    bytes = { 0xff, 6, 0, 1, 0, (uint8_t) kInputCell, (uint8_t) kGridCells, kWireStereo };
    rejected ("a wire ending outside the grid is rejected");

    bytes = { 0xff, 6, 0, 1, 0, (uint8_t) kOutputCell, (uint8_t) cell, kWireStereo };
    rejected ("a wire out of Out is rejected");

    bytes = { 0xff, 6, 0, 1, 0, (uint8_t) cell, (uint8_t) kInputCell, kWireStereo };
    rejected ("a wire into In is rejected");

    bytes = { 0xff, 6, 0, 1, 0, (uint8_t) cell, (uint8_t) cell, kWireStereo };
    rejected ("a self wire is rejected");

    bytes = { 0xff, 6, 0, 2, 0,
              (uint8_t) cell, (uint8_t) cellIndex (1, 1), kWireStereo,
              (uint8_t) cellIndex (1, 1), (uint8_t) cell, kWireStereo };
    rejected ("a wire cycle is rejected");

    bytes = { 0xff, 6, 0, 2, 0,
              (uint8_t) cellIndex (2, 2), (uint8_t) cellIndex (2, 7), kWireStereo,
              (uint8_t) cellIndex (2, 7), (uint8_t) cellIndex (2, 2), kWireStereo };
    rejected ("a disconnected wire cycle is rejected");

    bytes = { 0xff, 6, 0, 2, 0, (uint8_t) kInputCell, (uint8_t) kOutputCell, kWireStereo,
              (uint8_t) kInputCell, (uint8_t) kOutputCell, kWireStereo };
    rejected ("a duplicate wire is rejected");
    bytes = { 0xff, 6, 0, 1, 0, kInputCell, kOutputCell, 0 };
    rejected ("a bundle must have at least one route");
    bytes.back() = kWireAll + 1;
    rejected ("unknown route bits are rejected");

    const ChainGraph before = sentinel;
    check (sentinel.unserialize (nullptr, 0) < 0, "a null blob is rejected");
    check (sentinel == before, "the null blob left the graph unchanged");
}

void testGridGeometry()
{
    check (kGridCells == 40 && kBlockSlots == 36, "six of the forty cells hold no block bank");
    check (kGridCols == 10 && kGridRows == 4, "the grid is four rows of ten");
    check (kInputCell == cellIndex (1, 0), "In sits at row 1, column 0");
    check (kOutputCell == cellIndex (1, kGridCols - 1), "Out sits at row 1, last column");
    check (isSourceCell (kInputCell) && isSinkCell (kOutputCell),
           "In and Out are the only fixed cells");
    check (! isFixedCell (cellIndex (2, 0)) && ! isFixedCell (cellIndex (2, kGridCols - 1)),
           "the middle rows have no fixed cell");
    check (cellRow (kInputCell) == 1 && cellCol (kOutputCell) == kGridCols - 1, "rows and columns");
}
} // namespace

int main()
{
    std::printf ("Grid edits\n");
    testEdits();
    testConnections();
    testBranchesAndSums();
    testCycles();
    testRemoveWires();
    testSplice();
    testPins();
    testSignalPath();
    testFullGrid();
    testBypass();
    testGridGeometry();

    std::printf ("Validation\n");
    testValidation();

    std::printf ("Serialization\n");
    testSerialization();
    testDeviceIndices();
    testUnserializeRejects();

    std::printf ("%s\n", failures == 0 ? "chain_graph_test: PASS" : "chain_graph_test: FAIL");
    return failures == 0 ? 0 : 1;
}
