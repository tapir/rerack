#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")"
OUT=../../build/tools
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

fail()
{
    echo "check_dasm: $*" >&2
    exit 1
}

# 7F80 nop, 7F89 zac, 7F8B sovm, F900 0123 b, 6E01 ldpk, 2001 lac,
# 5001 sacl, 5801 sach, 7E05 lack, 8000 mpyk
printf '\x7F\x80\x7F\x89\x7F\x8B\xF9\x00\x01\x23\x6E\x01\x20\x01\x50\x01\x58\x01\x7E\x05\x80\x00' > "$TMP/tms-be.bin"
cat > "$TMP/tms-be.expected" <<'EOF'
0000: 7F80  nop
0001: 7F89  zac
0002: 7F8B  sovm
0003: F900 0123  b    0123h
0005: 6E01  ldpk 1
0006: 2001  lac  01h,0
0007: 5001  sacl 01h
0008: 5801  sach 01h,0
0009: 7E05  lack 05h
000A: 8000  mpyk 0000h
EOF
"$OUT/tms32010-dasm" "$TMP/tms-be.bin" > "$TMP/tms-be.actual"
diff -u "$TMP/tms-be.expected" "$TMP/tms-be.actual" || fail "tms32010-dasm big-endian"

# Same first words stored low byte first.
printf '\x80\x7F\x89\x7F\x00\xF9\x23\x01' > "$TMP/tms-le.bin"
cat > "$TMP/tms-le.expected" <<'EOF'
0000: 7F80  nop
0001: 7F89  zac
0002: F900 0123  b    0123h
EOF
"$OUT/tms32010-dasm" --le "$TMP/tms-le.bin" > "$TMP/tms-le.actual"
diff -u "$TMP/tms-le.expected" "$TMP/tms-le.actual" || fail "tms32010-dasm little-endian"

"$OUT/tms32010-dasm" --origin 0x100 --start 0x101 --count 2 "$TMP/tms-be.bin" > "$TMP/tms-range.actual"
cat > "$TMP/tms-range.expected" <<'EOF'
0101: 7F89  zac
0102: 7F8B  sovm
EOF
diff -u "$TMP/tms-range.expected" "$TMP/tms-range.actual" || fail "tms32010-dasm start/origin/count"

# LDX #$0060; JMP $8400; LDY #$1234; PSHS X; RTS; BRA to self.
printf '\x8E\x00\x60\x7E\x84\x00\x10\x8E\x12\x34\x34\x10\x39\x20\xFE' > "$TMP/m6809.bin"
cat > "$TMP/m6809.expected" <<'EOF'
8000: 8E 00 60  LDX    #$0060
8003: 7E 84 00  JMP    $8400
8006: 10 8E 12 34  LDY    #$1234
800A: 34 10  PSHS   X
800C: 39  RTS
800D: 20 FE  BRA    $800D
EOF
"$OUT/m6809-dasm" --origin 0x8000 "$TMP/m6809.bin" > "$TMP/m6809.actual"
diff -u "$TMP/m6809.expected" "$TMP/m6809.actual" || fail "m6809-dasm"

echo "check_dasm: all checks passed"
