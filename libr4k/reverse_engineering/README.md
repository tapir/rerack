# Reverb 4000 v1.11 firmware

```sh
make ghidra-prepare
```

This downloads `R4k_v111.wiz` and `4000reverb-manual.pdf` from the Internet Archive to `reverse_engineering/downloads/` using `curl`. It checks each new download against its SHA-256 and reuses the saved copies on later runs. Downloads and generated files stay out of Git.

`make extract` fetches just the WIZ if needed and writes raw images to `reverse_engineering/firmware/`. `manifest.csv` records the source byte ranges, load addresses, DSP word counts and SHA-256 for each image.

## Host

The WIZ is a raw flash update mapped at H8 address `0x008000`. Its 44-byte header starts with entry pointer `0x00802c` and identifies `R4000 V1.11`. The big-endian size at file offset `0x1a` is `0x0e0300`, equal to the full file length. In this image, byte `0x22` makes the sum of all bytes zero modulo 256. The entry disassembles as Hitachi H8/300H-compatible code in advanced mode with 24-bit targets. The exact controller part number is not established.

- `host_h8_code.bin` is the host code region, file offsets `[0x00002c, 0x04993c)`. Import it at `0x00802c`.
- `host_h8_init_data.bin` is the data copied from flash `0x05193c` to RAM `0x21006a` by the startup at `0x0080bc`. The startup also clears RAM `[0x211480, 0x21f8dc)`.
- Import `reverse_engineering/downloads/R4k_v111.wiz` at `0x008000` if disassembly needs ROM-resident presets, tables or strings. These are not a single region after DSP extraction. The lower host boot ROM is outside this update image.

A cross-binutils build for `h8300-elf` can disassemble the host:

```sh
h8300-elf-objdump -D -b binary -m h8300h --adjust-vma=0x802c \
  reverse_engineering/firmware/host_h8_code.bin
```

## DSP

The firmware contains eight application images for the seven named algorithms: VSS4 has separate 48 and 96 kHz family images; VSS4TS, VSS3, Reverb4, DVR2, NonLin2 and Ambiator share one image per algorithm across both rate slots. The `0x98`-byte host descriptor table at `H8:0x072694` is indexed by algorithm ID; the names match the factory presets. ID 5 has an empty descriptor. A shared audio bootstrap and two self-test transfers bring the total to 11 DSP images. The images use Motorola DSP56300-family instructions; the exact DSP part number is not established.

DSP binaries are raw big-endian 24-bit words. Import the full images at program word address `P:0x000000`. The host boots the 356-word audio bootstrap from `0x073130` (`H8:0x04f4e8`). Every application image repeats that prefix byte-for-byte; the host skips the copy and uploads the remaining words starting at `P:0x000164` (`H8:0x04f090`). The manifest's `upload_start_word` is the destination of the transfer, not the import address of the full file. Algorithm images contain data as well as code, so a linear disassembly does not establish code boundaries.

The self-test loader at `H8:0x010f16` selects images 2 or 5 and requests 512 words. The mode 5 output preserves that full transfer, but only its first 450 words belong to the DSP program; the tail runs into adjacent host data and strings. The self-tests are separate from the audio bootstrap and algorithms.

```sh
dsp56300-disasm -f u24be -s 0 -n 16 reverse_engineering/firmware/dsp_vss4_48k.be24.bin
```

`make ghidra-prepare` runs `make workspace` to write DSP disassembly, Ghidra LE24 imports, verified entry points and the 173 factory effect preset offsets under `build/workspace/`. This step requires `dsp56300-disasm`. Follow `build/workspace/IMPORT.txt` to import the images into Ghidra. For H8 disassembly too, run `python3 reverse_engineering/build_workspace.py --host-objdump h8300-elf-objdump`.

## Reference tests

`make check` replays audio, internal diagnostics and malformed-fixture tests offline. Public audio replay rebuilds configs from knob values and uses all four processing entry points without loading captured DSP state. It also checks recorded status streams and Ambiator layout words. Internal diagnostics replay individual DSP stages and host parameter math.

`make check-live` compares saved fixtures with the H8 simulator and patched [xemu](https://github.com/xemu-project/dsp56300). It records fresh preset and stage captures or re-executes firmware fragments from the saved checkpoint inputs. Outputs come from firmware, not the native port. Use `make record-fixtures` to save candidate DSP-only captures under `BUILD`.

`make verify-params` checks the packed coefficient fixtures for all seven effects against fresh firmware captures. `make record-params` regenerates them under `BUILD`.

The audio port is `X:0x5100..0x511F`: two input streams and four output streams of eight words each, which the interrupt walks with a step of 9 under a modulo of 8. The first two output streams are stereo audio from the previous eight-frame block. The other two carry DSP status. These checks do not verify physical hardware. The Ambiator preset setup writes pass-through words into the four sections of the wet input filter, so the firmware and the native render run that filter with the same coefficients. The filter stage is also captured on its own with random coefficients.

## Preset reference

The H8 reference applies `System Default` trims. Use `--dry` for a cold capture with the system Kill Dry switch off, or `--edit-dry` for a live edit. Use `--allow-silence` for cases where the controls legitimately mute the output. The bridge skips RTOS calls and batches control writes at the selected audio boundary, including Ambiator's four-line jobs. It advances the DSP one eight-frame block at effect-specific H8 waits without assuming a physical RTOS tick duration. For Ambiator Diffusion it also aligns the initially silent diffuser cursors with native initialization. See [control metadata](controls.md) for panel labels, bounds, and reference preset values.

`make reference-presets` captures a factory preset per image and saves the first 0x800 words of X and Y memory before audio input. `make reference-preset` takes `PRESET_IMAGE`, `PRESET_OFFSET` from `build/workspace/presets.csv`, and `PRESET_RATE` (`44.1`, `48`, `88.2` or `96`). Both save ordered H8 writes and stereo output under `BUILD`. The audio CSV includes aperture output from the previous block and wet output before the current block's mixer. When calling `r4k_record` directly, use `--snapshot-arena xy.u24be` to include delay memory, or `--snapshot-program p.be24.bin` to capture P memory after firmware patches.

`make verify-factory-presets` checks for nonzero firmware wet output before the mixer. `make verify-all-presets` compares every factory preset at all four rates with fresh emulator captures. Use `make verify-<effect>-presets` to check one effect, `PRESET_VERIFY_ARGS=--stress` for full-scale noise, or `PRESET_VERIFY_ARGS=--control` to compare against silent controls.

`make export-presets` writes the four factory banks to `build/factory_presets.json`, one ReRack plugin chain per preset, with the firmware knob values behind each catalog knob. `make verify-export-presets` rechecks the mapping against three sources: the firmware's page table must name a panel control at every word the export reads, each effect's reference preset must decode to the catalog's defaults, and each record's displayed decay must match its stored words. The record's dry word moves to `device_values` because the shipped System Default Kill Dry switch mutes it.

`make verify-setup` sweeps visible controls and joint settings and checks selected out-of-range API requests against H8 endpoint captures. Set `SETUP_VERIFY_ARGS='--effect nonlin2 --rate 48 --jobs 4'` to run a subset. Its report, mixer-related H8 write maps, and separate input, wet, and dry target words are saved under `BUILD/setup-coverage`. Use `--levels-only` to run just the mixer cases.

`make verify-panel-bounds` compares `tests/fixtures/panel-bounds.be32`, the front-panel window of every knob word, with the WIZ. `make record-panel-bounds` writes that table again. `make check` replays it offline against the windows the library clamps to.

`make verify-status` re-records the optional DSP status streams and compares the capture with the offline fixture. Older fixtures without `--status` retain their original format.

`make record-audio-coverage` runs the deterministic signal, impulse and silence cases with a tail at the longest tested decay. Use `AUDIO_COVERAGE_ARGS='--effect vss4ts --rate 48 --jobs 4'` for a subset or `AUDIO_COVERAGE_ARGS='--compact build/vss4ts-signal-48.u24be'` to regenerate the small regression separately.

`make verify-vss4-startup` checks the 88.2 and 96 kHz Large Hall captures (`0x04ec94`) against silent controls. The 512-block warmup leaves a small deterministic residue. The first eight output frames must match the silent run, and the wet signal must change in response to input. This tests the chosen startup sequence, not hardware startup or convergence to silence.

`make verify-recall` checks whether input history survives a same-effect preset recall. The bridge runs the H8 mute and load routines and steps the mixer task through mute release. Compare captures with noise versus silence before recall and identical input afterward. `r4k_record --recall` (after the five preset arguments) writes raw stereo big-endian Q23 with 8,192 frames on either side of the recall. It does not record the intervening control transfers, emulate the RTOS clock, or verify native recall timing.

The reference removes startup phase changes caused by advancing audio during host transfers. VSS3 and VSS4 keep their coefficient latch active while holding the tank, then restore the original tank before settling. DVR2 sends resolved H8 writes to a second DSP without audio interrupts between transfers. Audio and status are checked against the DSP reference, not hardware.

`make record-<effect>-preset` records impulse fixtures. `make record-preset-stress` records noise fixtures. `make record-controls` captures cold control cases. Set `FIXTURES` to an existing output directory to leave saved fixtures unchanged. `make check-swf` replays the software-float fixture; `make verify-swf` also checks it against the H8 routines.

`make verify-automation` compares fresh captures of H8 parameter edits during a running stream. `r4k_record --edit-frame` places an edit at a host frame; repeat `--edit-at frame parameter value` for a sequence. Edits in the same eight-frame aperture run in argument order. Sequences reject edits that advance the capture while waiting for the DSP. `make verify-edit-coverage` sweeps individual edits from two starting values at the four rates. Set `EDIT_COVERAGE_ARGS='--effect reverb4 --rate 48 --all-positions --jobs 4'` to run a subset at every aperture position. `make record-automation AUTOMATION_OUT=build/automation AUTOMATION_RATES='44.1 48 88.2 96'` records the same cases across all four rates. `make verify-vss4ts-types` compares all eight VSS-4 TS types on both engines and Build settings, from cold setup and after a type edit at every supported rate.

Build GNU GDB 18.1 with `--target=h8300-elf --enable-sim --disable-gdb --disable-doc --disable-nls --disable-werror --with-system-zlib`, then run `make all-sim` in its build directory. `H8_ROOT` must contain the GDB `src` and `build` directories. For the DSP, apply `xemu-modulo.patch` to xemu commit `425e1cd343401bc7a1bc1b41558bb834f6f7b5ac` and run `cargo build --locked --release -p dsp56300-emu-ffi`. The patch makes a step of exactly one buffer backward linear, which transfers target gains into the live ramp. It also makes a step longer than a power-of-two modulo buffer move whole buffers linearly and wrap its remainder inside the buffer it lands in. The audio port, the VSS-4 reflection taps and two DVR-2 delay taps use such steps. Upstream treats them as one wrap, which made those taps jump once per pass of their delay ring. The DSP56300 manual defines only steps of whole buffers, so the remainder rule is inferred from the firmware and not measured on a unit.

```sh
make reference-presets record-ambiator-preset H8_ROOT=/path/to/gdb-work \
  DSP_LIBS='/path/to/xemu/target/release/libdsp56300_emu_ffi.a -ldl -lpthread -lm' \
  BUILD=build/reference
```
