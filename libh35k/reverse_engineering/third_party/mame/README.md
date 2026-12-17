# MAME sources

Upstream: <https://github.com/mamedev/mame>

Pinned commit: `ecbaa509ee94411c1ff5cc392df3d783c8b445c3` (2026-11-27)

These files are vendored from MAME's `src/` tree.  Every file
below carries MAME's `license:BSD-3-Clause` header; the licence text is in
`LICENSE-BSD-3-Clause`.

## Files

```
src/devices/cpu/tms320c1x/tms320c1x.cpp
src/devices/cpu/tms320c1x/tms320c1x.h
src/devices/cpu/tms320c1x/tms320c1x_dasm.cpp
src/devices/cpu/tms320c1x/tms320c1x_dasm.h

src/devices/cpu/m6809/6x09dasm.cpp
src/devices/cpu/m6809/6x09dasm.h
src/devices/cpu/m6809/base6x09.lst
src/devices/cpu/m6809/m6809.cpp
src/devices/cpu/m6809/m6809.h
src/devices/cpu/m6809/m6809inl.h
src/devices/cpu/m6809/m6809.lst
src/devices/cpu/m6809/m6809make.py
```

`src/tools/jedutil.cpp` and `src/lib/util/jedparse.*` were not vendored:
`jedutil.cpp` includes `corestr.h`, `ioprocs.h` and `plaparse.h`, and
`ioprocs.cpp` needs the OSD file backend under `src/osd/`, so it does not
build from this small subset without pulling a large part of MAME.  No
non-BSD file was needed.

## Local changes

The TMS32010 core sets sticky OV on SUBC subtraction overflow without
saturating, even in overflow mode.

The build shims live outside this directory, in
`reverse_engineering/tools/shim/` and `reverse_engineering/harness/mame_shim/`.
