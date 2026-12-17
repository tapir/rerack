# ReRack Vintage Digital

NO WORKAROUND FIXES! If an effect doesn't sound right, that means the emulation was wrongly designed! You can't just put bandaid fixes over it until the problem is solved. You have to fix the emulator to be faithful to the actual hardware until the problem is gone.

- Run `make test` and `make test-asan` from `rerack-plugin/` for the plugin core and device integration tests.
- Run `make` to build the Linux VST3 bundle. It requires the X11, xcb, and OpenGL development headers.
- Run `make test-plugin` after a change to the plugin shell or the editor, which no other test links. It needs `xvfb-run` and the XTest and libpng development headers, for the vst3shot host under `tools/vst3shot` that it builds.
- Preserve device order for session compatibility. Keep each SDK’s `archive-rev` in `.gitmodules` in sync with its gitlink for source ZIP builds.