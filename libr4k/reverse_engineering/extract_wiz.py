# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Extract the host and DSP images from the Reverb 4000 v1.11 update."""

import argparse
import csv
import hashlib
import io
import struct
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parents[1]
WIZ_PATH = Path(__file__).resolve().parent / "downloads" / "R4k_v111.wiz"
WIZ_SHA256 = "28d2f5447196ae3e20861be48d435c27f57e4e119dcc2ea24972787c14632e21"
ROM_BASE = 0x8000
ALGORITHM_TABLE = 0x6A694
ALGORITHM_STRIDE = 0x98
RATE_SLOTS = (("48k", 0x24), ("96k", 0x5A))
ALGORITHMS = {
    2: "vss4",
    3: "vss4ts",
    4: "vss3",
    6: "reverb4",
    7: "dvr2",
    8: "nonlin2",
    9: "ambiator",
}
BOOTSTRAP_WORDS = 0x164


class Section(NamedTuple):
    filename: str
    offset: int
    size: int
    load_address: str
    words: int | None = None
    upload_start_word: str = ""
    algo_id: int | None = None
    rate_slots: str = ""


def sections(wiz: bytes) -> list[Section]:
    if hashlib.sha256(wiz).hexdigest() != WIZ_SHA256:
        msg = "expected the original Reverb 4000 v1.11 WIZ (SHA-256 mismatch)"
        raise ValueError(msg)

    bootstrap = Section(
        "dsp_bootstrap.be24.bin",
        0x6B130,
        3 * BOOTSTRAP_WORDS,
        "P:0x000000",
        BOOTSTRAP_WORDS,
        "0x000000",
    )
    prefix = wiz[bootstrap.offset : bootstrap.offset + bootstrap.size]
    result = [
        Section("host_h8_code.bin", 0x2C, 0x4993C - 0x2C, "0x00802c"),
        Section("host_h8_init_data.bin", 0x4993C, 0x52D52 - 0x5193C, "0x21006a"),
        bootstrap,
    ]
    for algo_id, name in ALGORITHMS.items():
        record = ALGORITHM_TABLE + algo_id * ALGORITHM_STRIDE
        images: dict[tuple[int, int], list[str]] = {}
        for rate, slot in RATE_SLOTS:
            words, pointer = struct.unpack_from(">HI", wiz, record + slot)
            offset = pointer - ROM_BASE
            if (
                not 0 <= offset < offset + 3 * words <= len(wiz)
                or words <= BOOTSTRAP_WORDS
                or not wiz.startswith(prefix, offset)
            ):
                msg = (
                    f"invalid DSP descriptor for {name} ({rate}) at {record + slot:#x}"
                )
                raise ValueError(msg)
            images.setdefault((offset, words), []).append(rate)
        for (offset, words), rates in images.items():
            suffix = f"_{rates[0]}" if len(images) > 1 else ""
            result.append(
                Section(
                    f"dsp_{name}{suffix}.be24.bin",
                    offset,
                    words * 3,
                    "P:0x000000",
                    words,
                    "0x000164",
                    algo_id,
                    "/".join(rates),
                )
            )

    for mode, offset in ((2, 0xD9F48), (5, 0xDA548)):
        result.append(
            Section(
                f"dsp_selftest_{mode}.be24.bin",
                offset,
                0x600,
                "P:0x000000",
                0x200,
                "0x000000",
            )
        )
    return result


def write_output(path: Path, data: bytes) -> None:
    try:
        with path.open("xb") as output:
            output.write(data)
    except FileExistsError:
        if path.read_bytes() != data:
            msg = f"{path} already exists with different contents; choose a fresh output directory"
            raise ValueError(msg) from None


def extract(source: Path, destination: Path) -> int:
    wiz = source.read_bytes()
    payloads = sections(wiz)
    destination.mkdir(parents=True, exist_ok=True)
    manifest = io.StringIO(newline="")
    writer = csv.writer(manifest)
    writer.writerow((*Section._fields, "rom_address", "sha256"))
    for section in payloads:
        data = wiz[section.offset : section.offset + section.size]
        write_output(destination / section.filename, data)
        writer.writerow(
            (
                section.filename,
                f"0x{section.offset:06x}",
                *section[2:],
                f"0x{ROM_BASE + section.offset:06x}",
                hashlib.sha256(data).hexdigest(),
            )
        )
    write_output(destination / "manifest.csv", manifest.getvalue().encode())
    return len(payloads)


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Extract the TC Electronic Reverb 4000 v1.11 WIZ."
    )
    parser.add_argument("wiz", nargs="?", type=Path, default=WIZ_PATH)
    parser.add_argument(
        "output", nargs="?", type=Path, default=ROOT / "reverse_engineering/firmware"
    )
    args = parser.parse_args()

    try:
        count = extract(args.wiz, args.output)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    print(f"Extracted {count} payloads to {args.output}")


if __name__ == "__main__":
    main()
