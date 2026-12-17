# Effect controls in firmware v1.11

Run `python3 reverse_engineering/control_metadata.py` to list the front-panel labels, signed raw bounds and starting words from the named reference presets. The bounds use the host accessor limits and the known NonLin-2 and VSS-4 TS menu ranges. Location, type, mode and other settings can narrow them further. The CSV keeps the saved words even when they fall outside a panel bound.

The effect loaders take knob values from the recalled preset. `System Default` is a separate system record, not a set of effect knob defaults. Use a named preset as a reproducible starting point, not zero-initialized knobs. `control_metadata.py` uses the presets recorded by `make check`, without applying Kill Dry to the saved words.

| Control | Firmware code and step |
|---|---|
| Most Wet/Dry levels | `-100` is off. `-99..-81` are 3 dB steps from -97 to -43 dB, `-80..0` are 0.5 dB steps from -40 to 0 dB. Reverb 4 uses its own level curve. |
| Packed Decay | VSS-3, VSS-4 and TS use 10 ms through raw 100 (1 s), then 100 ms per step. Reverb 4 has its own Decay range per type. The VSS-4 and TS C API takes milliseconds. |
| Frequency codes | The VSS-4, TS and VSS-3 logarithmic frequency controls use integer code steps along the frequency curve. Other effects have their own transforms. DVR-2 Hi Cut steps by 500 Hz; Q Scale is in tenths. |
| DVR-2 time controls | In the main mode, Decay is 4..45 in tenths of a second, Lo Decay is 5..20 in tenths, Hi Decay is 25..67 in hundredths (`67` is Max), and Pre Delay is 0..500 ms. Legacy mode quantizes these to the preset tables; Pre Delay steps through 0, 20, 40, and 60 ms. Legacy mode fixes tone and resolution controls. |
| Ambiator size and placement | Size uses percentage points (`100` is nominal). Shade runs `-30..30`, `0` is neutral. Panel Position runs `-63..63`, with `0` centered and about 30 degrees of travel in either direction. It changes the direct input tap, not the reflection field. |

VSS-3 floors Decay at code 10. Balance uses raw codes -127..127. Lo Cut runs codes 0..80 and Hi Cut codes 0..240, the same 1/80-decade curve from 20 Hz. Its raw setup accepts crossover codes 0..255 even where the panel offers a narrower range. The panel exposes Space Mod codes 0..5 (Off, Normal, Fast, Slow, MidFreq, Sync), and the setup takes codes 0..8. The stored codes 6..8 match Off in audio captures. Early Pattern offers codes 30..53. Position offers 0 Close and 1 Distant, and Width indexes the four columns of the Reverb Type's row. Size is available for voices 30..35, 41, 46 and 53; Close/Distant is available for 41, 42, 44, 46..51 and 53. Early Lo Cut (word 35) and internal slot 18 did not change writes or audio when swept between their bounds at all four rates in v1.11.

VSS-4 Position A and B use codes 8..40. Location determines which positions are offered; unoccupied preset codes fall back toward the center. Position B is unavailable at 88.2 and 96 kHz. Early Start and Stop are inclusive and exclusive bounds on each source's reflection sequence, expressed as percentages. Each bound is limited to 0..100; a Stop at or below Start keeps no reflections. In Level, Out Level, and List Position are not effect knobs.

NonLin-2 shares 500 ms between Attack, Hold, and Release. Hold starts at 10 ms. Lo Cut runs codes 0..160 and Hi Cut codes 128..240 on the same cut curve. For a combined request, setup limits Attack to the time Hold and Release leave, which can resolve below zero for an overfull request.

Use `r4k_reverb4_setup_window` to query a Reverb 4 type’s Decay, Pre Delay, and Modulation Type limits. `r4k_reverb4_setup_type_clamp` applies those limits before setup when editing like the panel. Setup alone preserves stored values within the global ranges, including Cozy Corner’s Modulation Type 0.

Both VSS-4 variants use panel decay ratio codes 1..250 and crossover code ranges 0..112 (Lo), 80..160 (Mid), and 112..240 (Hi). The filter design floors ratios below 10. TS Lo Damp accepts saved codes down to -36, even though the manual lists -18 dB as the lower display limit. TS Type uses codes 0..7, not the static descriptor’s 0..31.

Zero-initialized `dry_enabled` keeps the added Ambiator, DVR-2, NonLin-2, VSS-3 and VSS-4 dry paths muted. Reverb 4 and VSS-4 TS already exposed dry level; set their dry level to `-100` for wet-only operation. No rack-wide Kill Dry control is required by the library.
