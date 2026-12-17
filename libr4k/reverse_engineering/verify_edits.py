# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Check H8 edits from the reference preset and a second knob setting."""

import argparse
import csv
import struct
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
from typing import NamedTuple

from control_metadata import PANELS, Panel, labels, panel_bounds
from extract_wiz import ROOT, WIZ_PATH
from verify_presets import EFFECTS, RATES, run


class Edit(NamedTuple):
    panel: Panel
    rate: str
    word: int
    initial: int
    target: int
    frame: int
    reverb_type: int | None


def cases(wiz: bytes, panel: Panel, rate: str, all_positions: bool) -> list[Edit]:
    default = struct.unpack_from(f">{panel.words}h", wiz, panel.reference + 0x20)
    edits = []
    for word in sorted(labels(wiz, panel)):
        lo, hi = panel_bounds(wiz, panel, word)
        reverb_type = None
        if panel.effect == "nonlin2" and word in (5, 6, 7):
            hi = min(hi, 500 - sum(default[i] for i in (5, 6, 7) if i != word))
        elif panel.effect == "reverb4":
            # Soft Hall fixes modulation Type. RevType 9 exposes all three values.
            if word == 7:
                reverb_type = 9
            elif word == 0:
                lo, hi = 20, 150
            elif word == 1:
                lo, hi = 0, 100
        midpoint = (lo + hi) // 2
        active = (
            midpoint if midpoint != default[word] else (hi if hi != midpoint else lo)
        )
        for origin, initial in enumerate((default[word], active)):
            if origin and initial == default[word]:
                continue
            for i, target in enumerate(
                sorted({lo, midpoint, hi, default[word]} - {initial})
            ):
                positions = (
                    range(8) if all_positions else ((word + 3 * origin + i) % 8,)
                )
                for position in positions:
                    edits.append(
                        Edit(
                            panel,
                            rate,
                            word,
                            initial,
                            target,
                            1024 + position,
                            reverb_type,
                        )
                    )
    return edits


def compare(args: argparse.Namespace, edit: Edit) -> tuple[str, str]:
    panel, rate, word, initial, target, frame, reverb_type = edit
    family = 96 if rate in {"88.2", "96"} else 48
    effect = panel.effect
    image = f"vss4_{family}k" if effect == "vss4" else effect
    stem = f"{effect}-{rate}-{word}-{initial}-to-{target}-frame-{frame}"
    with TemporaryDirectory() as directory:
        fixture = Path(directory) / "edit.u24be"
        write_map = Path(directory) / "writes.csv"
        command = [
            str(args.build / "r4k_record"),
            str(args.wiz),
            str(args.firmware / f"dsp_{image}.be24.bin"),
            hex(panel.reference),
            rate,
            str(write_map),
            "--edit-dry",
            str(word),
            str(target),
            str(fixture),
            "--set",
            str(word),
            str(initial),
            "--edit-frame",
            str(frame),
            "--allow-silence",
        ]
        if reverb_type is not None:
            command.extend(("--set", "13", str(reverb_type)))
        error, _ = run(command)
        if not error:
            error, _ = run(
                [str(args.build / "r4k_check"), "--allow-noop", str(fixture)]
            )
        if error:
            if fixture.is_file():
                (args.out / f"{stem}.u24be").write_bytes(fixture.read_bytes())
            if write_map.is_file():
                (args.out / f"{stem}-writes.csv").write_bytes(write_map.read_bytes())
        return ("mismatch", error.partition("\n")[0]) if error else ("matches", "")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build/default")
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument(
        "--firmware", type=Path, default=ROOT / "reverse_engineering/firmware"
    )
    parser.add_argument("--out", type=Path, default=ROOT / "build/edit-coverage")
    parser.add_argument("--effect", action="append", choices=EFFECTS)
    parser.add_argument("--rate", action="append", choices=RATES)
    parser.add_argument(
        "--all-positions",
        action="store_true",
        help="repeat each edit at every aperture position",
    )
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    args.out.mkdir(parents=True, exist_ok=True)
    wiz = args.wiz.read_bytes()
    matrix = [
        edit
        for panel in PANELS
        if not args.effect or panel.effect in args.effect
        for rate in args.rate or RATES
        for edit in cases(wiz, panel, rate, args.all_positions)
    ]
    failed = 0
    report = args.out / "report.csv"
    print(f"{len(matrix)} edit cases", flush=True)
    with ThreadPoolExecutor(args.jobs) as pool, report.open("w", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(
            (
                "effect",
                "rate",
                "control",
                "initial",
                "target",
                "frame",
                "status",
                "error",
            )
        )
        for index, (edit, result) in enumerate(
            zip(
                matrix, pool.map(lambda edit: compare(args, edit), matrix), strict=True
            ),
            1,
        ):
            writer.writerow((edit.panel.effect, *edit[1:6], *result))
            failed += bool(result[1])
            if index % 50 == 0:
                stream.flush()
                print(f"{index}/{len(matrix)} checked, {failed} mismatches", flush=True)
    print(f"{len(matrix) - failed}/{len(matrix)} match: {report}")
    raise SystemExit(int(failed != 0))


if __name__ == "__main__":
    main()
