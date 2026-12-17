# vst3shot

Headless VST3 host for Linux: loads a plugin, runs audio in real time, opens its editor in an X11 window and writes PNG screenshots, optionally after replaying mouse and key input. `make test-plugin` runs the bundle in it.

## Build

    make vst3shot

Run from `rerack-plugin/`; the host is `build/tools/vst3shot`. Needs the Xlib, XTest and libpng development headers, and `xvfb-run` to run headless.

## Usage

    tools/vst3shot/vst3shot.sh <bundle.vst3> [--out f.png] [--wait ms] [--script f]
                  [--signal silence|sine|pink|white] [--freq hz] [--level dBFS] [--rate hz]
                  [--block n] [--bpm n] [--state f] [--save-state f] [--linger ms]
                  [--timeout ms] [--verbose]

- `vst3shot.sh` starts a private Xvfb (1280x1024x24, GLX, Mesa software rendering; `VST3SHOT_SCREEN` overrides the size).
- Defaults: sine 1 kHz at -12 dBFS, 48000 Hz, 512 frames, 120 BPM, `--wait 1500`, `--timeout 60000`.
- `--out` is written after `--wait`. Without `--out` and without `--script` it is `vst3shot.png`.
- `--state` is the raw `IComponent::setState` stream, restored before the editor opens. `--save-state` writes `getState` at the end.
- `--linger` keeps audio and the plugin's timers running that long after the editor closes, as a DAW does with a closed plugin window. Default 0.
- Watchdog timeout prints the stuck stage plus the main thread backtrace and exits 124. A crash prints the stage and backtrace and exits 128+signal.

## Script commands

One per line, `#` starts a comment. Coordinates are relative to the editor window.

    wait <ms>
    click <x> <y>        rclick <x> <y>        dblclick <x> <y>
    drag <x1> <y1> <x2> <y2>
    key <name>           X keysym, modifiers with +: Return, Escape, ctrl+a
    type <text>          rest of the line, typed key by key
    shot <file.png>

## Example

    tools/vst3shot/vst3shot.sh build/out/ReRackVintageDigital.vst3 \
        --signal sine --freq 1000 --level -12 --out build/default.png
    tools/vst3shot/vst3shot.sh build/out/ReRackVintageDigital.vst3 \
        --script tools/vst3shot/examples/open-b2-menu.txt

`examples/open-b2-menu.txt` clicks grid cell B2 and saves `build/b2-menu.png` with the effect menu open.
