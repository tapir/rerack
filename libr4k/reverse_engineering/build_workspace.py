# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Prepare verified Reverb 4000 images for disassembly and Ghidra import."""

import argparse
import csv
import subprocess
from collections.abc import Iterator
from pathlib import Path

from extract_wiz import ALGORITHMS, ROM_BASE, ROOT, WIZ_PATH, sections

DSP_FORMAT = "DSP56300:LE:24:default"
PRESET_TABLE = 0x6A760
PRESET_MAGIC = bytes.fromhex("23456789")


def audio_handler(words: list[int]) -> int:
    targets = [
        words[i + 2]
        for i in range(len(words) - 3)
        if words[i : i + 2] == [0x071410, 0x60F400] and words[i + 3] == 0x071510
    ]
    if len(targets) != 1 or not 0 < targets[0] < len(words):
        msg = "expected one P:0x14 audio interrupt installer"
        raise ValueError(msg)
    return targets[0]


def preset_rows(wiz: bytes) -> Iterator[tuple[str, int, str, str, str]]:
    for bank_index in range(4):
        ptr = PRESET_TABLE + bank_index * 4
        bank = int.from_bytes(wiz[ptr : ptr + 4], "big") - ROM_BASE
        bank_name = wiz[bank : bank + 0x20].split(b"\0", 1)[0].decode("ascii")
        count = int.from_bytes(wiz[bank + 0x2A : bank + 0x2C], "big")
        if wiz[bank + 0x20 : bank + 0x24] != PRESET_MAGIC or not 1 <= count <= 64:
            msg = f"malformed factory preset bank at {bank:#x}"
            raise ValueError(msg)
        for index in range(count):
            record = bank + 0x40 + index * 0x200
            parameters = record + 0x70
            if wiz[record + 0x60 : record + 0x64] != PRESET_MAGIC:
                msg = f"malformed preset at {record:#x}"
                raise ValueError(msg)
            effect = int.from_bytes(wiz[parameters : parameters + 2], "big")
            name = wiz[record : record + 0x20].split(b"\0", 1)[0].decode("latin-1")
            yield bank_name, index + 1, name, ALGORITHMS[effect], f"0x{parameters:06x}"


def prepare(
    wiz: bytes, output: Path, disassembler: str, host_objdump: str | None
) -> None:
    images = sections(wiz)
    output.mkdir(parents=True, exist_ok=True)
    entries = []
    for image in images:
        data = wiz[image.offset : image.offset + image.size]
        if image.words is None:
            if host_objdump and image.filename == "host_h8_code.bin":
                host = output / image.filename
                host.write_bytes(data)
                with (output / "host_h8_code.asm").open("wb") as asm:
                    subprocess.run(
                        [
                            host_objdump,
                            "-D",
                            "-b",
                            "binary",
                            "-m",
                            "h8300h",
                            "--adjust-vma=0x802c",
                            host,
                        ],
                        stdout=asm,
                        check=True,
                        timeout=30,
                    )
            continue
        name = image.filename.removesuffix(".be24.bin")
        with (output / f"{name}.asm").open("wb") as asm:
            subprocess.run(
                [disassembler, "-f", "u24be", "--color", "never"],
                input=data,
                stdout=asm,
                check=True,
                timeout=30,
            )
        chunks = [data[i : i + 3] for i in range(0, len(data), 3)]
        (output / f"{name}.le24.bin").write_bytes(
            b"".join(chunk[::-1] for chunk in chunks)
        )
        if image.algo_id is not None:
            handler = audio_handler([int.from_bytes(chunk, "big") for chunk in chunks])
            entries.append((name, "reset", "0x000000"))
            entries.append((name, "overlay_start", "0x000164"))
            entries.append((name, "audio_interrupt", f"0x{handler:06x}"))
            entries.append((name, "wet_dry_mix", f"0x{handler + 0x1A2:06x}"))
    with (output / "entrypoints.csv").open(
        "w", encoding="utf-8", newline=""
    ) as manifest:
        writer = csv.writer(manifest)
        writer.writerow(("image", "name", "program_word_address"))
        writer.writerows(entries)
    with (output / "presets.csv").open("w", encoding="utf-8", newline="") as manifest:
        writer = csv.writer(manifest)
        writer.writerow(("bank", "number", "preset", "algorithm", "parameter_offset"))
        writer.writerows(preset_rows(wiz))
    (output / "IMPORT.txt").write_text(
        f"Import each *.le24.bin into its own raw binary program at base 0, language {DSP_FORMAT}.\n"
        "Ghidra byte addresses are 3 times the program word addresses in entrypoints.csv.\n"
        "Assembly files are linear sweeps and may disassemble embedded data as instructions.\n",
        encoding="utf-8",
    )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument("--output", type=Path, default=ROOT / "build/workspace")
    parser.add_argument("--disassembler", default="dsp56300-disasm")
    parser.add_argument("--host-objdump")
    args = parser.parse_args()
    try:
        prepare(
            args.wiz.read_bytes(), args.output, args.disassembler, args.host_objdump
        )
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    print(f"Workspace written to {args.output}")


if __name__ == "__main__":
    main()
