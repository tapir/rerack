# ReRack Vintage Digital

ReRack is an iPlug2 VST3 host for vintage digital effects. Each linked library provides
its catalog, processing engines, timing and factory preset conversion. Run `make catalog`
to see the effects and controls in a build.

The **4 x 10 grid** has **In** at B1 and **Out** at B10. Place up to **36 blocks** in the
38 remaining cells. Each copy of an effect has independent settings.
Every cable carries L and R unchanged. An output can feed several inputs. Incoming cables add
left to left and right to right, even at an empty junction. An unconnected input receives silence.
Connections can run backwards but cannot close a loop. A bypassed block passes its input
through. Only paths from **In** to **Out** play. Every block knob is an automatable parameter
of its slot, named after its cell, effect and knob (`B3 EQ: Gain`), so placing a block moves
no other parameter's ID.

**Block strip.** Every block has the same three controls in place of the devices' own level and
mix knobs: **Input Gain** (-24 to +24 dB) before the effect, **Mix** (0 to 100 %, equal power)
between the effect and its dry signal, and **Output** (Off at -60 dB, up to +24 dB) after both.
The dry is taken after Input Gain, preserves polarity and waits for the wet engine's processing latency.
At 100 % and 0 dB only the aligned effect is heard. If a device inverts both paths,
the strip restores both polarities together. New blocks use the library's native mix and level.
Imported presets map native levels to the closest strip settings. A strip cannot reproduce an
internal dry sum or pan: its dry path always uses the wired L and R separately.

To drive an effect harder without changing dry gain, raise Input Gain and lower Output by the same
number of dB. **Trim** remains available through the host for saved presets and automation.
It adds to Input Gain and subtracts from Output, and defaults to 0 dB.

**Linking.** Block and master strip controls have independent L and R automation lanes.
Click **Linked** to split a pair. Relinking preserves the offset. Linked edits stop when either
side reaches its limit. Right-click the link to match one side to the other. Equal linked values
share one knob. Link affects editor gestures only, never playback of automation.

**Editor.** Click an empty cell to place a block, or right-click a block and choose **Change Effect**.
Browse **By Device** to see a unit's categories, or **By Category** to compare effects across units.
Each category entry starts with the device name, such as **H3500 Band Delay**.

Click a socket on either side of a block. Choose a green **+** to connect or a red **x** to
disconnect. Escape cancels. You can also drag between blocks or double-click a cable to remove it.
To insert an effect, click an empty cell just above or below a forward cable in the same row.
If overlapping cables would connect unrelated paths, choose another cell. Deleting a block
reconnects its inputs to its outputs.

**Wet Input.** Select an effect block to choose what it processes after the incoming cables
have been summed. The choice affects only that block's wet signal. Dry and bypass keep both
channels unchanged. The effect keeps its native output, including any stereo spread.

- **Stereo-input effects:** **Stereo** (default) passes L and R through. **Mono** sends
  `(L+R)/2` to both inputs. **Left** sends L to both, **Right** sends R to both and
  **Swap** sends R to the left input and L to the right.
- **Mono-input effects:** **Mono** (default) sends `(L+R)/2`. **Left** or **Right** sends
  just that channel.

The choices follow the effect's current input layout. An unavailable choice falls back to
that layout's default. Replacing the effect resets Wet Input.

Use the block and master strips to adjust levels. For echoes, add a delay effect.
The top bar holds the **Presets** menu, the loaded preset's name and notes as a tooltip,
De-pop, a **DAW** toggle, one **BPM** field and a **Tap** button.
The BPM field shows the tempo the blocks follow: the host's while DAW is on and the host plays one,
Manual BPM otherwise. Typing a number there sets Manual BPM and turns DAW off. Tapping sets Manual
BPM to the average of the last four intervals (a gap over 2 s starts over) and turns DAW off too.

**Routing.** Each block runs at its device rate. Blocks at the same rate share converters where the routing
allows it. The plugin aligns both channels and all parallel paths before each sum, including
inside a group (island). It compensates for processing and conversion, not the sound of an effect:
echoes, reverb pre-delay, moving pitch taps and filter phase remain audible. Internal
minimum-phase converters align at low frequencies. The plugin also reports an infinite
tail so the host keeps processing after the input stops.

A fully bypassed island passes audio at the host rate without converter latency. A bypassed
block in an active island shares its timing but keeps its full-band dry signal.
LFOs follow the song position at the block's
input, including the latency up to that point.

**Tempo.** Blocks follow the top bar by default. A chip at the bottom of the block strip
reads **Follow** or the block's own BPM. A click offers
Follow or Own BPM, 20 to 300 with fractions. The chip appears on every block whose effect has a
tempo knob or a knob that can sync. An Own BPM belongs to the slot: changing the block's effect keeps
it, and the project saves it. It is not a host parameter, so a DAW cannot automate it. A block that
leaves the tempo runs its own beat, its synced knobs included. Beat-based modulation follows its own tempo when Song Lock is on.

The devices' own BPM knobs are not shown: the block's tempo
stands in for them, and their host parameters keep their values. A tempo knob's value box shows the
note, then what that note really runs, built from the library's own report: `1/4 = 500.0 ms` on a
delay or `1/8 = 4.00 Hz` on an LFO. The box turns amber when the effect reaches its limit.
An inactive division shows the knob's own text only.

**Song position.** Song Lock follows the host transport when the host reports its
position. Each engine specifies whether it can align modulation and whether it uses
beats or seconds. Playback starts, jumps, latency changes and waking a resting block
can realign modulation without clearing a reverb or delay tail. With De-pop enabled,
the engine's alignment settings determine whether a jump glides or crossfades.
Turn Song Lock off to let the modulation run freely.

**Full-band dry.** What a block passes dry never meets its effect, so the plan takes those paths out
of the converted signal and adds them back from the unconverted input, at the host rate. A block at
Mix 0 % and a bypassed block in a live island pass their input full band at any host rate,
aligned to the same output sample on both channels. At Mix 100 % nothing is added.

**Converters.** Each rate domain converts the host rate to its device's and back; **Converters** in
the master panel chooses how. Studio, the default, uses linear-phase filters. Live reduces latency with minimum-phase
filters. Live aligns low frequencies to the reported sample. High frequencies arrive later, so parallel paths may not line up across
the entire band. Changing the setting builds the plan again and swaps it in like a graph edit, and the
new latency goes to the host; with Latency on Fixed the plan is padded up to the fixed figure in
either mode. It is a host parameter saved with the project, not part of a preset.

**Sync.** A chip under every time knob (delay times, pre-delays, decays, attacks, releases) and
every LFO rate knob opens a menu of note values: 4/1 (four bars) down to 1/32, each straight,
dotted (D) or triplet (T). Off keeps the knob's own value. Synced, the engine gets the raw value
nearest to the note's length (time knobs) or to one cycle per note (rate knobs, nearest by ratio) at
the block's tempo, and the value box shows the note and that value. A note the knob cannot
reach stops at its limit and turns the chip amber. The knob and its host parameter keep the value
set by hand, and typing a note such as `1/8D` into the value box sets the note. The value box also
follows a tempo change. A knob that a Tempo knob already drives has no chip. The notes live in the plugin state and in a block's optional `sync` object of a
preset file, not in host parameters, and changing a block's effect clears them. A change of tempo
moves the raw value and crossfades like any other knob change. Editing the graph, a note or a
block's tempo marks the project changed for the host.

**Rate knobs.** An LFO, sweep or sample and hold rate the device shows as a bare index shows its
speed in Hz too, `2.25 Hz (70)`, and takes either: a typed `2.3 Hz` is the nearest index. The library
provides the conversion for controls with a defined periodic rate.

**Automation.** Host points take effect at their sample offsets. Between points the plugin
samples continuous ramps at least every 16 frames. Strip smoothing and De-pop still apply.
Converter and fixed-latency changes require a new plan.

**De-pop** is on by default. A knob or Wet Input change crossfades only that block's wet signal
over 15 ms, through the block's shadow engine; rapid updates use the latest settings after the
fade. Outside the fade the block renders directly. A cable or block change fades the output out
over 5 ms, swaps the plan and fades it back in, so two plans never run at once. Switching
De-pop off lets a running fade finish without resetting the effect. A transient stored inside a
delay effect may still be heard later.

**Meters.** The input meter shows both channels before Wet Input. The output meter shows what
the block passes on. Each channel has a peak, a hold of 1.5 s and a clip
latch. Click a lane to clear its clip or the red marker on the tile to clear both. A sample at or
above full scale at either place latches, since the unit's float to fixed conversion clips there
and the next unit or the host's would clip at the output. The knob panel shows both beside the
strip, on a scale that runs from 6 dB under the unit's least significant bit to +6 dBFS and marks
that bit. Every tile
carries a thin bar of its output level. A bypassed block meters nothing, and a slot's meters start
over when its block changes.

**Master section.** Selecting In or Out opens the master panel in the knob panel's place. Its
**Input Gain** (-24 to +24 dB) sits before the chain, **Mix** (0 to 100 %, equal power, 100 % by
default) blends the chain's output with the dry signal after Input Gain, and **Output** (Off at
-60 dB, up to +24 dB) follows both, ahead of the limiter. They are the block strip's controls and
gains, with separate L and R host parameters for each. They glide over
10 ms. The dry is the full band input delayed by exactly the chain's latency at the host rate, so
Mix 0 % at 0 dB returns the input sample aligned and bit for bit, and a graph edit that changes the
latency moves the dry delay along with the swapped plan. The panel's meters are the chain's input,
after Master Input Gain, and the host's output, after the limiter, on a scale from -96 dBFS, with the
same peak hold and clip latch as a block's.

**Latency.** The host receives one delay for the active graph, including converters and limiter
lookahead. Host bypass passes the original input at that same delay. The plugin notifies the host
when the active delay changes, even with the editor closed.

**Fixed Latency** (0 to 250 ms, default 20 ms) sets a minimum for the whole plugin. In Fixed mode
the chain and master dry use any remaining time as padding. Changing blocks or toggling the
limiter does not change the report unless the processing needs more than the chosen time.
The host then receives the actual longer delay.

**Output guard.** Input samples that are not finite become 0. If the chain produces a non-finite
sample, the plugin mutes the affected segment, resets the engines, delay lines and converters, fades back in over
5 ms and reports the reset.

**Limiter** is off by default and sits in the master panel. It is a stereo-linked lookahead
peak limiter on the output: no sample passes
-0.3 dBFS, the gain releases over 100 ms, and while it is on the plugin reports its 1.5 ms
lookahead toward total latency. Switching it fades the output out and in again, 5 ms each way.

**Host reset.** A host's setupProcessing and its setProcessing (false) reset the plugin. At the rate
and block size the plan was built for that clears nothing: the converters, delay lines,
engines and output stage keep their tails, which carry on from where they were when the host
resumes. Only the output guard clears the plan. A new rate or block size builds the plan again and
starts every engine over.

**State.** Projects store the graph, Wet Input choices, parameter banks, sync notes and block
tempos. Projects require matching parameter counts and device effect IDs. Projects and presets
that use an effect outside the plugin catalog cannot load.

**Older projects and presets.** A common channel selection on all cables into a block becomes
its Wet Input. A unity L+R sum becomes the Mono average. Other custom wiring becomes plain
stereo, so these files can sound different. H3500 mono inputs without a saved choice default
to **Mono**. Choose **Left** to hear the left channel alone as on the hardware.

**Presets.** User presets store the cables, Wet Input choices, block knobs, strip values and links,
including Master Mix. A single level applies to both sides.
A block without its own tempo follows the main BPM. Master Input Gain and Output default to 0 dB.
The bundle includes only factory presets whose effects are all available in the plugin.
Factory presets omit Master Mix so loading them leaves both values and their link alone.
The **Presets** menu groups factory presets by hardware, then by bank where applicable.
For example, choose **DP/4 > 1U > 050 - Small Room Reverb** or
**G Major 2 > 001 - Tri Chorus and Delay**.
**Load From File** and **Save To File** ask for a path in a text field of the top
bar rather than in the native file dialog: that dialog needs GTK, which crashes the host under
Wayland. Both start in the last user folder, initially your home folder. Save asks before replacing
a file and won't write into the factory folder. Saving under another name renames the preset.
A factory file is read strictly, so an unknown unit, effect or knob, a value outside its
window, or a cell or cable the grid rejects is an error. A user file is read leniently: the reader
clamps values that are out of range, drops the keys the grid no longer has, and reports what it
changed. Either way, the editor says what it clamped or why it failed.

## Requirements

- Linux with the X11, xcb and OpenGL development headers
- GNU Make 4.3 or newer, a C17/C++17 compiler, Git, pkg-config and Python 3.11 or newer

## Build

```sh
git clone https://github.com/tapir/rerack.git
cd rerack/rerack-plugin
make            # the VST3 bundle, build/out/ReRackVintageDigital.vst3
make test       # build and run the tests
make test-asan  # the tests again under ASan and UBSan
make test-plugin  # exercise the VST3 processor and editor in headless hosts under ASan
make vst3shot   # build the headless editor and screenshot host
make install    # copy the bundle into ~/.vst3, replacing an older copy
make clean      # remove build/
make catalog    # build/catalog.json for the plugin and build/device-catalog.json for all effects
make factory-presets  # regenerate the banks in build/factory-presets for comparison
```

Run `make catalog` before the libraries' `make export-presets` when a catalog has changed.
Compare regenerated banks with the upgraded presets in the bundle.
A normal build needs no firmware.

`make` fetches missing third-party SDKs on the first build, including from a source ZIP.
The plugin links the five sibling libraries in a fixed order to keep existing sessions compatible.
`make check-descriptors` checks the shared interface. The test targets include each
library's host integration tests.

`make test-plugin` builds the vst3shot host under `tools/vst3shot`, which needs the XTest and libpng
development headers, and runs it with `xvfb-run`.

Variables can be overridden on the command line, for example `make -j16`,
`make VST3_DIR=/usr/local/lib/vst3 install`, `make BUILD=/tmp/vintage-digital`,
`make IPLUG2=../iPlug2` or `make DEVICE_ROOT=/path/to/libraries` for alternate sources.
