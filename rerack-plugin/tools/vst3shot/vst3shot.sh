#!/bin/sh
# Runs vst3shot on a private Xvfb with GLX and Mesa software rendering.
here=$(dirname "$(readlink -f "$0")")
bin=${VST3SHOT_BIN:-$here/../../build/tools/vst3shot}
[ -x "$bin" ] || { echo "vst3shot.sh: $bin missing, run make vst3shot first" >&2; exit 1; }
export LIBGL_ALWAYS_SOFTWARE=${LIBGL_ALWAYS_SOFTWARE:-1}
exec xvfb-run -a -s "-screen 0 ${VST3SHOT_SCREEN:-1280x1024x24} +extension GLX -nolisten tcp" "$bin" "$@"
