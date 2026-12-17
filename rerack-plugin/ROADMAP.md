# ReRack roadmap

Start with block bypass automation and browsing effects by type.
Sizes are one developer's working time: **S** under 1 day, **M** 2 to 5 days, **L** 1 to 3 weeks.
**Lib** marks work inside an effect library.

## Control: automation, modulation, MIDI

- [ ] **Block bypass as a parameter (M).** Bypass is a graph edit: no automation, a 5 ms fade of the
  whole output and a possible latency change. Make it a parameter per block that fades only that
  block, with a choice of muting its output or its input so the tail rings out.
- [ ] **Soft host bypass (M).** Crossfade to the delayed input instead of switching instantly.
- [ ] **Smooth automation (L).** Every knob change crossfades two engines over 15 ms, and a change that
  arrives during a fade waits for it, so a sweep moves about 66 times a second at twice the block's
  CPU. Class each knob as gliding, stepping or restarting, and crossfade only the last two.
- [ ] **Macros and a short parameter list (M).** The host lists unused banks as Spare. Hide the unused ones and add 8 named macro knobs, each mapped to block knobs with a
  range.
- [ ] **Modifiers (L).** Nothing moves a knob but the host. Add LFO, envelope follower and step
  sequencer sources for any knob.
- [ ] **MIDI in (M).** The plugin takes no MIDI. Add controller learn for knobs, bypass and tap, and
  program change for presets. Let libraries handle note-based voice allocation (Lib).
- [ ] **Scenes (L).** A preset holds one state. Add eight scenes per preset, each with every block's
  bypass and strip, switched without a gap and automatable.
- [ ] **Side-chain input (M).** Add the host's side-chain bus as a second source cell.

## Editor: one workflow

- [ ] **Effect browser by type (M).** The effect menu opens on device names. Open on the type
  (Reverb, Delay, Modulation, Pitch, Dynamics, Filter and EQ, Amp) with the device as a tag, and add
  a search field.
- [ ] **One vocabulary (L).** Each effect keeps its device's knob names, page order and
  value text, and some knobs show a raw index. Use one page order for every effect
  (time, tone, modulation, level) and physical units everywhere, with the device's own name in the
  tooltip. Decoding hardware tables is Lib work.
- [ ] **Undo, redo and A/B (M).** An edit cannot be taken back or compared.
- [ ] **Block operations (M).** A drag only draws a cable. Add move, swap, duplicate, copy and paste of
  a block with its settings.
- [ ] **Knob ergonomics (S).** A knob takes a drag, a double click and a typed value. Add fine drag
  with Shift, the mouse wheel, the host's context menu and a tooltip per knob.
- [ ] **Resizable editor (M).** The window is fixed at 920 x 660.
- [ ] **File dialogs (M).** Loading and saving a preset file asks for a typed path, because the GTK
  dialog crashes under Wayland. Use the desktop portal.

## Presets: one library

- [ ] **Preset browser (M).** Presets sit in a menu nested by device and bank. Add search, type and
  device tags, favourites, previous and next, a user folder and a modified marker.
- [ ] **Chains across devices (M).** Ship a bank that combines effects from multiple devices.
- [ ] **Block presets (M).** Loading a preset replaces the whole chain. Let a device preset load into
  one block, and let a block save its own.
- [ ] **Multi-unit presets (L, Lib).** Export multi-unit configurations as chains.
- [ ] **Spillover (L).** A preset change that swaps an effect drops its tail after a 5 ms fade. Let the
  old chain ring out under the new one.
- [ ] **Host preset list (M).** The host's own preset browser sees nothing.

## Release

- [ ] **CLAP, macOS and Windows (L each).** The build is VST3 on Linux only. The CLAP SDK is checked
  out and not built.
- [ ] **CI (M).** Nothing builds or tests on a push. Run the build, `make test`, `make test-asan`,
  `make test-plugin` and a plugin validator on every push.
- [ ] **CPU budget (M).** No test tracks what an effect costs and no meter shows it. Add a per-effect
  benchmark to the tests and a CPU readout per block.
- [ ] **User manual (M).** The README is the only documentation and it is written for developers.
