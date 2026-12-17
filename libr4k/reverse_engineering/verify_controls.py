# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Compare sampled setup controls and joint settings against H8/DSP captures."""

import argparse
import csv
import os
import struct
from collections.abc import Iterator
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
from typing import NamedTuple

from control_metadata import PANELS, Panel, labels, panel_bounds
from extract_wiz import ROOT, WIZ_PATH
from verify_presets import EFFECTS, RATES, run


class Case(NamedTuple):
    panel: Panel
    rate: str
    name: str
    raw: dict[int, int]
    firmware: dict[int, int]
    dry: bool
    trace: bool


# The endpoint oracle requires a known API limit and a safe H8 value.
CLAMP_WORDS = {
    "ambiator": (0, 1, 2, 3, 4, 5, 6, 7),
    "dvr2": (3, 5, 11, 12, 13, 14, 15, 31, 32),
    "nonlin2": (2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14),
    "reverb4": (0, 1, 10, 11, 12, 13),
    "vss3": (6, 7, 8, 14, 15, 16, 29, 30, 31, 49, 50, 51),
    "vss4": (6, 26, 27, 28, 29, 30, 31, 32),
    "vss4ts": (
        0,
        4,
        6,
        9,
        10,
        11,
        12,
        13,
        14,
        15,
        20,
        24,
        26,
        29,
        30,
        31,
        32,
        33,
        34,
        35,
    ),
}


LEVEL_WORDS = {
    "ambiator": (2, 3, 7),
    "dvr2": (3, 5),
    "nonlin2": (2, 3),
    "reverb4": (10, 11, 12),
    "vss3": (27, 28, 29, 30, 51),
    "vss4": (4, 5, 6, 33),
    "vss4ts": (18, 19, 38, 39),
}


def sample(lo: int, hi: int, default: int) -> list[int]:
    count = min(32, hi - lo + 1)
    return sorted(
        {lo + i * (hi - lo) // max(count - 1, 1) for i in range(count)} | {default}
    )


def normalize(
    panel: Panel, initial: tuple[int, ...], raw: dict[int, int]
) -> dict[int, int]:
    result = raw.copy()
    if panel.effect == "nonlin2" and raw.keys() & {5, 6, 7}:
        attack = min(500, max(0, raw.get(5, initial[5])))
        hold = min(500, max(10, raw.get(6, initial[6])))
        release = min(500, max(0, raw.get(7, initial[7])))
        # The H8 panel accessor applies the envelope budget before preset load.
        result.update({5: min(attack, 500 - hold - release), 6: hold, 7: release})
    return result


def cases(wiz: bytes, panel: Panel, rate: str) -> Iterator[Case]:
    initial = struct.unpack_from(f">{panel.words}h", wiz, panel.reference + 0x20)
    controls = []
    for word in sorted(labels(wiz, panel)):
        lo, hi = panel_bounds(wiz, panel, word)
        level = word in LEVEL_WORDS[panel.effect]
        for value in sample(lo, hi, initial[word]):
            raw = {word: value}
            name = f"{word}-{value}"
            ref = normalize(panel, initial, raw)
            requested = {key: raw.get(key, initial[key]) for key in ref}
            yield Case(panel, rate, name, requested, ref, True, level)
            if level:
                yield Case(panel, rate, f"{name}-kill-dry", requested, ref, False, True)
        if word in CLAMP_WORDS[panel.effect]:
            api_lo, api_hi = lo, hi
            if panel.effect == "vss3" and word in (14, 15, 16):
                api_lo, api_hi = 0, 255
            for boundary, value in ((api_lo, api_lo - 1), (api_hi, api_hi + 1)):
                ref = normalize(panel, initial, {word: boundary})
                requested = {key: initial[key] for key in ref} | {word: value}
                yield Case(
                    panel, rate, f"{word}-clamp-{value}", requested, ref, True, False
                )
        controls.append((word, lo, hi))
    for step in range(4):
        knobs = {word: lo + step * (hi - lo) // 3 for word, lo, hi in controls}
        yield Case(
            panel,
            rate,
            f"joint-{step}",
            knobs,
            normalize(panel, initial, knobs),
            True,
            True,
        )


def mixer_words(wiz: bytes, panel: Panel, rate: str, write_map: Path) -> dict[str, str]:
    descriptor = 0x72694 - 0x8000 + panel.algorithm * 0x98
    image = descriptor + (0x5A if rate in {"88.2", "96"} else 0x24)
    target = struct.unpack_from(">I", wiz, image + 8)[0] + 0x10
    groups = {
        "input": ((1, target), (1, target + 1)),
        "wet": ((1, target + 2), (1, target + 4)),
        "dry": ((1, target + 3), (1, target + 5)),
        "input_trim": ((1, target + 8), (1, target + 9)),
        "output_trim": ((1, target + 10), (1, target + 11)),
    }
    if panel.effect == "ambiator":
        groups["dry_tap"] = ((0, 0x334), (0, 0x341))
        groups["reflection_mix"] = tuple(
            (0, address) for address in range(0x335, 0x34E) if address != 0x341
        )
    elif panel.effect == "reverb4":
        groups["early"] = tuple((1, word) for word in range(0x106, 0x10C))
        groups["reverb"] = tuple((1, word) for word in range(0x10C, 0x110))
    elif panel.effect == "vss3":
        groups["early"] = tuple((1, word) for word in range(0x1C1, 0x1C9))
        groups["reverb"] = ((1, 0x1C9), (1, 0x1CA))
        groups["reverb_balance"] = ((1, 0x126), (1, 0x129))
    elif panel.effect == "vss4":
        dual = rate in {"88.2", "96"}
        groups["early"] = ((1, 0x20D),) if dual else ((1, 0x235), (1, 0x236))
        groups["reverb"] = ((1, 0x15D), (1, 0x15E))
    with write_map.open(newline="") as stream:
        writes = {
            (int(row["space"]), int(row["address"], 16)): row["word"]
            for row in csv.DictReader(stream)
        }
    return {
        name: " ".join(writes.get(address, "-") for address in addresses)
        for name, addresses in groups.items()
    }


def compare(args: argparse.Namespace, case: Case, wiz: bytes) -> str:
    panel, rate, _, raw, writes, dry, trace = case
    effect = panel.effect
    family = 96 if rate in {"88.2", "96"} else 48
    image = f"vss4_{family}k" if effect == "vss4" else effect
    stem = f"{effect}-{rate}-{case.name}"
    with TemporaryDirectory() as directory:
        fixture = Path(directory) / "capture.u24be"
        write_map = Path(directory) / "writes.csv"
        command = [
            str(args.build / "r4k_record"),
            str(args.wiz),
            str(args.firmware / f"dsp_{image}.be24.bin"),
            hex(panel.reference),
            rate,
            str(write_map) if trace else os.devnull,
            "--stress",
            str(fixture),
            "--allow-silence",
        ]
        for word, value in writes.items():
            command.extend(("--set", str(word), str(value)))
        if dry:
            command.append("--dry")
        error, _ = run(command)
        if not error:
            changed = {
                word: value for word, value in raw.items() if writes[word] != value
            }
            if changed:
                data = bytearray(fixture.read_bytes())
                # Store the API request in the header without changing the H8 capture.
                header = (19 if dry else 11) + (
                    3 if effect in {"dvr2", "vss3", "vss4"} else 0
                )
                width = 3 if effect == "ambiator" else 2
                for word, value in changed.items():
                    start = header + width * word
                    data[start : start + width] = (value & 0xFFFF).to_bytes(
                        width, "big"
                    )
                fixture.write_bytes(data)
            error, _ = run([str(args.build / "r4k_check"), str(fixture)])
        if trace and write_map.is_file():
            (args.out / f"{stem}-writes.csv").write_bytes(write_map.read_bytes())
            with (args.out / f"{stem}-levels.csv").open("w", newline="") as stream:
                writer = csv.writer(stream)
                writer.writerow(("path", "h8_target_words"))
                writer.writerows(mixer_words(wiz, panel, rate, write_map).items())
        if error and fixture.is_file():
            (args.out / f"{stem}.u24be").write_bytes(fixture.read_bytes())
        return error.partition("\n")[0]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build/default")
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument(
        "--firmware", type=Path, default=ROOT / "reverse_engineering/firmware"
    )
    parser.add_argument("--out", type=Path, default=ROOT / "build/setup-coverage")
    parser.add_argument("--effect", action="append", choices=EFFECTS)
    parser.add_argument("--rate", action="append", choices=RATES)
    parser.add_argument(
        "--levels-only", action="store_true", help="compare only mixer controls"
    )
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    args.out.mkdir(parents=True, exist_ok=True)
    wiz = args.wiz.read_bytes()
    matrix = [
        case
        for panel in PANELS
        if not args.effect or panel.effect in args.effect
        for rate in args.rate or RATES
        for case in cases(wiz, panel, rate)
        if not args.levels_only or (case.trace and not case.name.startswith("joint-"))
    ]
    failures = 0
    report = args.out / "report.csv"
    print(f"{len(matrix)} setup cases", flush=True)
    with ThreadPoolExecutor(args.jobs) as pool, report.open("w", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(
            ("effect", "rate", "case", "requested", "firmware", "dry", "error")
        )
        results = pool.map(lambda case: compare(args, case, wiz), matrix)
        for index, (case, error) in enumerate(zip(matrix, results, strict=True), 1):
            writer.writerow(
                (
                    case.panel.effect,
                    case.rate,
                    case.name,
                    case.raw,
                    case.firmware,
                    case.dry,
                    error,
                )
            )
            if error:
                failures += 1
            if index % 100 == 0:
                stream.flush()
                print(
                    f"{index}/{len(matrix)} checked, {failures} mismatches", flush=True
                )
    print(f"{len(matrix) - failures}/{len(matrix)} match: {report}")
    raise SystemExit(int(failures != 0))


if __name__ == "__main__":
    main()
