#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
cosim=build/harness/h35k_cosim
out=$(mktemp -d build/harness/trace-check.XXXXXX)
trap 'rm -rf "$out"' EXIT

"$cosim" --program 109 --bio-phase 90 --signal noise --samples 600 \
  --firmware-trace "$out/boundary.csv" >"$out/boundary.log"
awk -F, '
  $2 == "input" && $3 == 1 { right[$1] = $5 < 0 ? $5 + 65536 : $5 }
  $2 == "dsp_in" && $4 == 7 && $1 % 832 == 0 { ++reads; bad += $5 != right[$1] }
  $2 == "dsp_in" && $4 == 4 && $8 != $7 { ++steps; bad += $8 != ($7 + 1) % 65536 }
  END { if (reads != 600 || steps == 0 || bad) exit 1 }
' "$out/boundary.csv"

"$cosim" --program 102 --bio-phase 90 --signal noise --samples 12000 --edit 2 50 \
  --firmware-trace "$out/shift.csv" >"$out/shift.log"
awk -F, '
  function feedback(word) {
    word *= code
    return word < 0 ? int((word - 255) / 256) : int(word / 256)
  }
  $2 == "dsp_in" { dsp[$3]++ }
  $2 == "dac_write" {
    n = ++write_count[$3]; write_at[$3, n] = $1 + 0; write_word[$3, n] = $5
    if ($5 != 0) writes[$3]++
  }
  $2 == "mdac" && $4 == 4 { start = $1 + 832; code = $5 }
  $2 == "input" && $3 == 0 { input[$1] = $5 }
  $2 == "conversion" {
    n = ++edge_count[$3]; edge_at[$3, n] = $1 + 0; edge_word[$3, n] = $5
    if ($3 == 0) word[$1] = $5
    if ($5 != 0) conversions[$3]++
  }
  $2 == "dsp_in" && $4 == 7 && $1 % 832 >= 416 { adc[$1] = $5 >= 32768 ? $5 - 65536 : $5 }
  END {
    if (!(dsp[1] && dsp[2] && dsp[3] && writes[0] && writes[1] &&
          conversions[0] && conversions[1] && code)) exit 1
    for (ch = 0; ch < 2; ++ch) {
      write = 1
      for (i = 1; i <= edge_count[ch]; ++i) {
        while (write <= write_count[ch] && write_at[ch, write] < edge_at[ch, i]) ++write
        if (write > 1 && edge_word[ch, i] != write_word[ch, write - 1]) exit 1
      }
    }
    for (tick in adc) {
      if (tick < start) continue
      frame = int(tick / 832) * 832
      edge = int(tick / 416) * 416
      if (!(edge in word) || adc[tick] != input[frame] + feedback(word[edge])) exit 1
      if (adc[tick] != input[frame] + feedback(word[frame - 416])) ++different
    }
    if (!different) exit 1
  }
' "$out/shift.csv"

"$cosim" --program 104 --bio-phase 90 --signal noise --samples 26000 --edit 2 50 \
  --edit-at 2200 4 700 --edit-at 4500 6 -400 --firmware-trace "$out/reverse.csv" >"$out/reverse.log"
awk -F, '
  $2 == "midi" {
    if (midi % 12 == 0) first_byte[midi / 12] = $1
    if (midi % 12 == 11 && $1 != first_byte[int(midi / 12)] + 156 * 832) bad = 1
    ++midi
  }
  $2 == "dac_write" && $5 != 0 { slot[$3, $1 % 832]++ }
  END {
    if (bad || midi != 36 || first_byte[0] != 0 || first_byte[1] != 2200 * 832 ||
        first_byte[2] != 4500 * 832 || length(slot) != 6 ||
        !slot[0, 64] || !slot[0, 368] || !slot[0, 640] ||
        !slot[1, 72] || !slot[1, 328] || !slot[1, 632]) exit 1
  }
' "$out/reverse.csv"

"$cosim" --program 112 --bio-phase 90 --signal noise --samples 22000 --edit 4 1 \
  --edit-at 450 29 60 --edit-at 900 25 1200 --edit-at 1350 27 -550 \
  --firmware-trace "$out/stutter.csv" >"$out/stutter.log"
"$cosim" --program 102 --bio-phase 90 --signal noise --samples 16000 --edit 2 50 \
  --edit-at 250 4 700 --firmware-trace "$out/dual-adc.csv" >"$out/dual-adc.log"
check_feedback_pair() {
  awk -F, -v dsp="$2" -v first="$3" -v write_phase="$4" -v end="$5" -v select_first="${6:-0}" '
  function signed(word) { return word >= 32768 ? word - 65536 : word }
  function floor_div(value, divisor) {
    return value < 0 ? int((value - divisor + 1) / divisor) : int(value / divisor)
  }
  function read_left(tick, sample) {
    while (edge <= edges && edge_at[edge] <= tick) held = edge_word[edge++]
    return sample + floor_div(held * code, 256)
  }
  $2 == "mdac" && $4 == 4 { start = int($1 / 832) + 1; code = $5 }
  $2 == "input" && $3 == 0 { input[int($1 / 832)] = $5 }
  $2 == "conversion" && $3 == 0 { ++edges; edge_at[edges] = $1 + 0; edge_word[edges] = $5 }
  $2 == "dsp_in" && $3 == dsp && $4 == 7 { adc[$1] = signed($5) }
  $2 == "dsp_out" && $3 == dsp && $4 == 4 && $1 % 832 == write_phase { writes[$1] = signed($5) }
  END {
    if (!code) exit 1
    edge = 1
    for (f = start; f < end; ++f) {
      t = f * 832
      a = read_left(t + first, input[f]); b = read_left(t + 752, input[f])
      write = t + 832 + write_phase
      if (!((t + first) in adc) || !((t + 752) in adc) || !(write in writes) ||
          adc[t + first] != a || adc[t + 752] != b ||
          writes[write] != (select_first ? a : floor_div(a + b, 2))) exit 1
      if (a != b) ++distinct
    }
    if (distinct < 100) exit 1
  }
' "$1"
}
check_feedback_pair "$out/reverse.csv" 1 680 576 25999
check_feedback_pair "$out/stutter.csv" 2 472 560 21999
check_feedback_pair "$out/dual-adc.csv" 1 680 576 15999 1

"$cosim" --program 119 --bio-phase 90 --samples 1200 --edit 1 800 \
  --firmware-trace "$out/edit.csv" >"$out/edit.log"
awk -F, '
  $2 == "midi" { ++midi; last = $1 }
  $2 == "host_word" && $1 > last { delivered[$1]++ }
  END { if (midi != 12 || last != 156 * 832 || length(delivered) < 2) exit 1 }
' "$out/edit.csv"

"$cosim" --program 111 --bio-phase 90 --samples 2000 --edit 2 1000 \
  --firmware-trace "$out/max-q.csv" >"$out/max-q.log"
awk -F, '
  $2 == "host_word" && $4 == 328 { sequence = sequence $5 " "; times[$1]++ }
  END { if (sequence != "15 16 15 3 " || length(times) != 4) exit 1 }
' "$out/max-q.csv"

"$cosim" --program 106 --bio-phase 90 --samples 30000 --edit 7 0 \
  --firmware-trace "$out/repeat.csv" >"$out/repeat.log"
awk -F, '
  $2 == "host_word" && ($4 == 576 || $4 == 577) {
    step = int(n / 2) % 328
    if (n % 2 == 0) {
      next_word = step == 327 ? 0 : 32767 - 100 * (step + 1)
    } else {
      next_word = step >= 9 ? 30895 : 29198 + 200 * step
    }
    if ($1 <= last || $4 != 577 - n % 2 || $5 != next_word) bad = 1
    last = $1
    ++n
  }
  END { if (n != 1312 || bad) exit 1 }
' "$out/repeat.csv"

"$cosim" --program 108 --bio-phase 90 --samples 135000 --edit 2 50 \
  --firmware-trace "$out/length.csv" >"$out/length.log"
awk -F, '
  $2 == "host_word" && ($4 == 1088 || ($4 >= 1054 && $4 <= 1065)) {
    if (n < 110) {
      value = 32767 - 300 * (n + 1)
      if ($4 != 1088 || $5 != (value < 0 ? 0 : value)) bad = 1
    } else if (n < 122) {
      if ($4 != 1054 + n - 110) bad = 1
    } else {
      value = 300 * (n - 121)
      if ($4 != 1088 || $5 != (value > 32767 ? 32767 : value)) bad = 1
    }
    if ($1 <= last) bad = 1
    last = $1
    ++n
  }
  END { if (n != 232 || bad) exit 1 }
' "$out/length.csv"

if "$cosim" --program 102 --firmware-trace "$out/invalid.csv" --prefill-delay 1 > /dev/null; then
  echo "firmware trace accepted a direct delay-memory write" >&2
  exit 1
fi
if "$cosim" --program 104 --samples 1000 --firmware-trace "$out/invalid.csv" \
    --edit 4 700 --edit-at 100 6 -400 > /dev/null; then
  echo "firmware trace accepted overlapping MIDI messages" >&2
  exit 1
fi
test ! -e "$out/invalid.csv"
printf '%s\n' 'Unmodified firmware trace checks passed.'
