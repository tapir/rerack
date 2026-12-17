# ReRack

ReRack Vintage Digital is a Linux VST3 plugin for chaining vintage digital effects.
Its five C17 libraries also work independently, without a plugin SDK, firmware or emulator.

## Build the plugin

Install GNU Make 4.3+, Git, a C17/C++17 toolchain, pkg-config and development headers for X11, X11-xcb, xcb, Xext, OpenGL and GLX.

```sh
git clone https://github.com/tapir/rerack.git
cd rerack
make -j4
make install  # replaces ~/.vst3/ReRackVintageDigital.vst3
```

A GitHub source ZIP works too. Run `make` inside the extracted folder.
The first build fetches missing third-party SDKs over HTTPS. Later builds work offline.
See the [plugin guide](rerack-plugin/README.md) for controls, presets and tests.

## Use a library independently

Choose [Ensoniq DP/4](libdp4/), [TC Electronic G-Major 2](libgmajor2/),
[Eventide H3500](libh35k/), [Rocktron Intellifex LTD](libifx/) or [TC Electronic Reverb 4000](libr4k/).
Each library can be copied out and built on its own. For example:

```sh
make -C libdp4
make -C libdp4 check
make -C libdp4 install PREFIX="$HOME/.local"
```

`make libs` builds all five static libraries without downloading SDKs.
See each library's guide for its API, supported sample rates and verification tools.

## License

ReRack code is licensed under [GPL-3.0-only](LICENSE).
