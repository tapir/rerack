#!/bin/sh
# The plugin's shell and editor in the headless vst3shot host, which keeps audio running while it
# clicks through the editor and after it closes it: plugin_shell_test.sh VST3SHOT BUNDLE [LIBASAN].
# Fails on a host crash, a sanitizer report, or a wiring edit that does not reach the saved state.
# The clicks are positions in the 920 x 660 editor.
set -eu

host=$1
bundle=$2
asan=${3:-}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

fail() {
    echo "plugin_shell_test: $1" >&2
    [ -f "${2:-}" ] && tail -n 40 "$2" >&2
    echo "plugin_shell_test: FAIL"
    exit 1
}

# run NAME: replays $work/NAME.txt, leaves the state the host saved in $work/NAME.state.
run() {
    log=$work/$1.log
    state=${2:-}
    LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a -s "-screen 0 1280x1024x24 +extension GLX -nolisten tcp" \
        env HOME="$work" ${asan:+LD_PRELOAD="$asan"} ASAN_OPTIONS=detect_leaks=0 \
        "$host" "$bundle" --script "$work/$1.txt" --signal pink --wait 600 --linger 400 \
        ${state:+--state "$work/$state.state"} --save-state "$work/$1.state" > "$log" 2>&1 || fail "$1: the host failed" "$log"

    if grep -q "AddressSanitizer\|runtime error" "$log"; then
        fail "$1: a sanitizer report" "$log"
    fi

    [ -s "$work/$1.state" ] || fail "$1: no state was saved" "$log"
}

cat > "$work/untouched.txt" <<'EOF'
wait 300
EOF

# The In to Out cable deleted from its right-click Delete Cable menu.
cat > "$work/unwire.txt" <<'EOF'
wait 300
rclick 460 156
wait 400
click 450 186
wait 500
EOF

# The same, then In dragged back to Out, restoring the default cable.
cat > "$work/rewire.txt" <<'EOF'
wait 300
rclick 460 156
wait 400
click 450 186
wait 400
drag 54 156 865 156
wait 500
EOF

cat > "$work/disconnect.txt" <<'EOF'
click 91 156
wait 200
click 829 156
wait 300
EOF

cat > "$work/connect.txt" <<'EOF'
click 829 156
wait 200
click 91 156
wait 300
EOF

cat > "$work/double.txt" <<'EOF'
dblclick 460 156
wait 300
EOF

cat > "$work/escape.txt" <<'EOF'
click 91 156
wait 200
key Escape
click 865 156
wait 300
EOF

cat > "$work/left.txt" <<'EOF'
click 460 156
click 389 628
wait 300
EOF

cat > "$work/mono.txt" <<'EOF'
click 865 156
click 320 628
wait 300
EOF

cat > "$work/sum.txt" <<'EOF'
click 865 156
click 600 628
wait 250
click 368 285
click 714 284
wait 300
EOF

cat > "$work/pins.txt" <<'EOF'
click 865 156
click 600 628
wait 250
click 540 285
drag 225 145 692 145
drag 225 145 692 190
click 714 284
wait 300
EOF

cat > "$work/stereo.txt" <<'EOF'
click 865 156
click 258 628
wait 300
EOF

# An acyclic backwards cable from In to the empty cell above it.
cat > "$work/backward.txt" <<'EOF'
wait 300
drag 54 156 54 90
wait 500
EOF

# Dual Delay exists on two devices. Type-ahead in a category must match the device prefix.
cat > "$work/device.txt" <<'EOF'
click 144 140
wait 300
type dp
key Right
type del
key Right
type dual
key Return
wait 400
EOF

cat > "$work/category.txt" <<'EOF'
click 144 140
wait 300
type del
key Right
type dp
key Down
key Down
key Return
wait 400
EOF

# Output is the last strip row. A click below its link must not edit another parameter.
cat > "$work/output.txt" <<'EOF'
click 144 156
click 788 564
wait 300
EOF

cat > "$work/relink.txt" <<'EOF'
click 144 156
click 748 564
click 788 580
wait 300
EOF

# A block placed at B2, a knob turned and typed, its sync menu, a page, the master panel, a cable
# dragged to an empty cell, the block bypassed and deleted, and the Presets menu.
cat > "$work/tour.txt" <<'EOF'
wait 300
click 144 140
wait 300
type del
key Right
type dp
key Return
wait 500
drag 243 405 243 350
wait 200
click 243 360
wait 300
type 120 ms
key Return
wait 300
click 243 461
wait 400
key Escape
wait 200
click 55 475
wait 300
click 865 156
wait 400
drag 760 411 760 380
wait 400
rclick 144 156
wait 300
click 140 204
wait 400
drag 144 156 330 90
wait 400
rclick 144 156
wait 300
click 141 270
wait 500
click 60 24
wait 700
key Escape
wait 200
EOF

cat > "$work/channels.txt" <<'EOF'
wait 300
rclick 460 156
wait 350
click 440 216
wait 350
click 540 285
drag 225 190 692 145
wait 250
click 714 284
wait 300
EOF

cat > "$work/cancel.txt" <<'EOF'
wait 300
rclick 460 156
wait 350
click 440 216
wait 350
click 540 285
wait 250
click 615 284
wait 300
EOF

# Focus starts on Stereo. Tab to Clear, press it, then tab to Apply.
cat > "$work/keyboard.txt" <<'EOF'
wait 300
rclick 460 156
wait 350
click 440 216
wait 350
key Tab
key Tab
key Tab
key Tab
key Return
key Tab
key Tab
key Return
wait 350
EOF

cat > "$work/factory.txt" <<'EOF'
click 54 18
wait 700
key End
key Right
key End
key Right
key End
wait 250
key Return
wait 500
EOF

cat > "$work/unbanked.txt" <<'EOF'
click 54 18
wait 700
key Home
key Down
key Down
key Down
key Right
key Home
wait 250
key Return
wait 500
EOF

cat > "$work/links.txt" <<'EOF'
wait 300
click 54 156
wait 300
click 340 416
drag 354 417 354 452
wait 250
click 302 415
drag 251 417 251 391
wait 300
EOF
cp "$work/untouched.txt" "$work/restored.txt"

for name in untouched unwire rewire disconnect double escape left pins backward device category tour channels cancel keyboard factory unbanked; do
    run "$name"
done

run stereo left
cmp -s "$work/left.state" "$work/untouched.state" && fail "Left did not change the stereo pair"
cmp -s "$work/left.state" "$work/pins.state" || fail "Left did not feed both inputs from the left channel"
cmp -s "$work/stereo.state" "$work/untouched.state" || fail "Stereo did not restore the stereo pair"

run mono
run sum
run restored mono
cmp -s "$work/mono.state" "$work/untouched.state" && fail "Mono did not change the stereo pair"
cmp -s "$work/sum.state" "$work/untouched.state" && fail "Advanced Sum did not change the stereo pair"
cmp -s "$work/mono.state" "$work/sum.state" && fail "Mono and unattenuated Sum saved the same route"
cmp -s "$work/mono.state" "$work/restored.state" || fail "Mono changed on restore"

run connect disconnect
cmp -s "$work/unwire.state" "$work/disconnect.state" || fail "clicking the connected socket did not disconnect"
cmp -s "$work/untouched.state" "$work/connect.state" || fail "connecting from the input did not restore stereo"
cmp -s "$work/unwire.state" "$work/double.state" || fail "double-click did not disconnect the cable"
cmp -s "$work/untouched.state" "$work/escape.state" || fail "Escape did not cancel the pending connection"

cmp -s "$work/untouched.state" "$work/device.state" && fail "By Device did not place a block"
cmp -s "$work/device.state" "$work/category.state" || fail "By Category did not select the same Dual Delay"

run output device
run relink output
cmp -s "$work/device.state" "$work/output.state" && fail "Output did not split in the third strip row"
cmp -s "$work/device.state" "$work/relink.state" || fail "Relinking Output left a strip edit"

cmp -s "$work/untouched.state" "$work/unwire.state" && fail "Delete Cable left the saved graph as it was"
cmp -s "$work/untouched.state" "$work/rewire.state" || fail "re-cabling In to Out did not restore the saved graph"
cmp -s "$work/untouched.state" "$work/backward.state" && fail "a backwards cable left the saved graph as it was"

cmp -s "$work/unwire.state" "$work/keyboard.state" || fail "Keyboard Clear and Apply did not remove the wire"
cmp -s "$work/untouched.state" "$work/cancel.state" || fail "Cancel changed the saved graph"
cmp -s "$work/untouched.state" "$work/channels.state" && fail "Channel drag left the stereo pair intact"
cmp -s "$work/unwire.state" "$work/channels.state" && fail "Channel drag left the cable disconnected"

cmp -s "$work/untouched.state" "$work/factory.state" && fail "The last banked preset did not load"
cmp -s "$work/untouched.state" "$work/unbanked.state" && fail "The unbanked preset did not load"
cmp -s "$work/factory.state" "$work/unbanked.state" && fail "Both menu paths loaded the same preset"

presets="$bundle/Contents/Resources/presets"
cp "$presets/DP4 4U - 061 - Vocoder Preset.json" "$work/roles.json"
cp "$presets/Intellifex LTD - 081 - Chorus Pan Reverb.json" "$work/wet.json"
for name in roles wet; do
    cat > "$work/$name.txt" <<EOF
click 54 18
wait 500
key Home
key Return
wait 300
key ctrl+a
type $work/$name.json
key Return
wait 500
EOF
    run "$name"
    cmp -s "$work/$name.state" "$work/untouched.state" && fail "Could not load $name"
done

# The carrier takes Left while the modulator keeps Left: LL and LR on the same cable.
cat > "$work/carrier.txt" <<'EOF'
click 144 156
click 498 628
wait 300
key Home
key Down
key Return
wait 300
EOF
sed 's/click 865 156/click 144 156/' "$work/pins.txt" > "$work/feed.txt"
run carrier roles
run feed roles
cmp -s "$work/carrier.state" "$work/roles.state" && fail "The carrier channel did not change"
cmp -s "$work/carrier.state" "$work/feed.state" || fail "The carrier edit changed the modulator feed"

cat > "$work/wetleft.txt" <<'EOF'
click 144 156
click 390 628
wait 300
EOF
run wetleft wet
run restored wetleft
cmp -s "$work/wetleft.state" "$work/wet.state" && fail "The mono wet selector had no effect"
cmp -s "$work/wetleft.state" "$work/restored.state" || fail "The mono wet input changed on restore"

cat > "$work/replace.txt" <<'EOF'
click 54 18
wait 700
key Home
key Down
key Return
wait 300
key Return
wait 300
key End
key Return
wait 300
EOF
sed 's/key End/key Home/' "$work/replace.txt" > "$work/keep.txt"
echo original > "$work/preset.json"
run keep
grep -qx original "$work/preset.json" || fail "Cancel overwrote a file"
run replace
grep -q '"name": "preset"' "$work/preset.json" || fail "Replace did not save the preset"

run links channels
cmp -s "$work/channels.state" "$work/links.state" && fail "Split and linked edits did not reach the host"
run restored links
cmp -s "$work/links.state" "$work/restored.state" || fail "Channel and link state changed on restore"

echo "plugin_shell_test: PASS"
