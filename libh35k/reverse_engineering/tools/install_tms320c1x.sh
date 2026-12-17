#!/usr/bin/env bash
# Install coleleavitt/unlace's TMS320C1x SLEIGH module into Ghidra and smoke-test it.
set -euo pipefail

UNLACE_COMMIT=09580b708393a8ed72c3807e4a43001f4d7cf943
GHIDRA_DIR=${GHIDRA_DIR:-/opt/ghidra}
UNLACE_CACHE=${UNLACE_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/h35k/unlace}
PYGHIDRA_PYTHON=${PYGHIDRA_PYTHON:-$HOME/.local/share/gmajor2/pyghidra/bin/python}
DEST=$GHIDRA_DIR/Ghidra/Processors/TMS320C1x

if [ ! -d "$UNLACE_CACHE/.git" ]; then
	mkdir -p "$(dirname "$UNLACE_CACHE")"
	timeout 300 git clone --filter=blob:none --no-checkout https://github.com/coleleavitt/unlace.git "$UNLACE_CACHE"
fi

git -C "$UNLACE_CACHE" sparse-checkout set specs/Ghidra/Processors/TMS320C1x
if ! git -C "$UNLACE_CACHE" cat-file -e "$UNLACE_COMMIT^{commit}" 2>/dev/null; then
	timeout 300 git -C "$UNLACE_CACHE" fetch --depth 1 origin "$UNLACE_COMMIT"
fi
git -C "$UNLACE_CACHE" checkout --detach --force "$UNLACE_COMMIT"

sudo rm -rf "$DEST"
sudo mkdir -p "$DEST"
sudo cp -a "$UNLACE_CACHE/specs/Ghidra/Processors/TMS320C1x/." "$DEST/"
sudo cp "$UNLACE_CACHE/LICENSE" "$DEST/LICENSE.txt"
sudo touch "$DEST/Module.manifest"
sudo chown -R root:root "$DEST"
sudo chmod -R a+rX "$DEST"
sudo timeout 300 "$GHIDRA_DIR/support/sleigh" -a "$DEST/data/languages"
sudo chmod a+r "$DEST/data/languages"/*.sla

if [ ! -x "$PYGHIDRA_PYTHON" ]; then
	echo "install_tms320c1x: PyGhidra Python not found: $PYGHIDRA_PYTHON" >&2
	exit 1
fi

PYTHONWARNINGS=ignore::DeprecationWarning "$PYGHIDRA_PYTHON" - "$GHIDRA_DIR" <<'PY'
import os
import struct
import sys
import tempfile

import pyghidra

pyghidra.start(install_dir=sys.argv[1])

from ghidra.app.cmd.disassemble import DisassembleCommand
from ghidra.util.task import ConsoleTaskMonitor

TMS_WORDS = [0x7F80, 0x7F89, 0x7F8B, 0xF900, 0x0123, 0x6E01,
             0x2001, 0x5001, 0x5801, 0x7E05, 0x8000]


def disassemble(blob, language, addresses):
	with tempfile.TemporaryDirectory() as td:
		path = os.path.join(td, "smoke.bin")
		with open(path, "wb") as f:
			f.write(blob)
		with pyghidra.open_program(path, project_location=td, project_name="smoke",
		                           analyze=False, language=language, compiler="default") as api:
			program = api.getCurrentProgram()
			actual = str(program.getLanguage().getLanguageID())
			if actual != language:
				raise SystemExit(f"language {language} loaded as {actual}")
			space = program.getAddressFactory().getDefaultAddressSpace()
			for address in addresses:
				DisassembleCommand(space.getAddress(address), None, False).applyTo(
					program, ConsoleTaskMonitor())
			return [(str(ins.getAddress()), ins.toString())
			        for ins in program.getListing().getInstructions(True)]


tms = disassemble(b"".join(struct.pack(">H", w) for w in TMS_WORDS),
                  "TMS320C1x:BE:16:default", range(len(TMS_WORDS)))
print("TMS320C1x:BE:16:default:")
for address, text in tms:
	print(f"  {address}: {text}")

m6809 = disassemble(bytes([0x8E, 0x00, 0x60, 0x39]), "6809:BE:16:default", [0])
print("6809:BE:16:default:")
for address, text in m6809:
	print(f"  {address}: {text}")
PY

echo "install_tms320c1x: installed $UNLACE_COMMIT into $DEST"
