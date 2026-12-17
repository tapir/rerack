# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Record and replay the long deterministic audio coverage fixtures.

Every case runs the deterministic stereo pattern of tests/r4k_signal.h through
the firmware in the emulator with r4k_record, then through the native library
with r4k_check. The tail after the input is the effect's longest decay, and the
recorder sets the decay knobs to their maximum first. Nothing here is committed;
use --compact to write the one small offline regression fixture.
"""

import argparse
import math
import os
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RATES = ("44.1", "48", "88.2", "96")
MODES = ("signal", "impulse", "silence")
INPUT_BLOCKS = 2048  # four pattern cycles, including the pitch transition window
EFFECTS = {
    "ambiator": ("ambiator", "0x0562d4", 12.0, ()),
    "dvr2": ("dvr2", "0x05c914", 5.5, (("11", "45"), ("16", "1"))),
    "dvr2-crystal": ("dvr2", "0x04ee94", 5.5, (("11", "45"), ("16", "1"))),
    "nonlin2": ("nonlin2", "0x063754", 3.0, ()),
    "reverb4": ("reverb4", "0x04f094", 21.0, (("0", "290"),)),
    "vss3": ("vss3", "0x04f294", 21.0, (("4", "290"),)),
    "vss4": ("vss4", "0x0584d4", 21.0, (("0", "290"),)),
    "vss4ts": ("vss4ts", "0x05ff14", 21.0, (("2", "290"), ("22", "290"))),
}


def rate_hz(rate: str) -> int:
    return round(float(rate) * 1000)


def image(effect: str, rate: str) -> str:
    if effect == "vss4":
        return "vss4_96k" if rate in {"88.2", "96"} else "vss4_48k"
    return EFFECTS[effect][0]


def run(arguments: list[str]) -> tuple[str, str]:
    try:
        result = subprocess.run(
            arguments,
            capture_output=True,
            text=True,
            timeout=1800,
            check=False,
        )
    except (OSError, subprocess.SubprocessError) as error:
        return "", str(error)
    if result.returncode != 0:
        return "", result.stderr.strip() or f"exit status {result.returncode}"
    return result.stdout.strip(), ""


def record(
    build: Path,
    wiz: Path,
    firmware: Path,
    effect: str,
    rate: str,
    mode: str,
    input_blocks: int,
    tail_blocks: int,
    fixture: Path,
) -> str:
    _, table_offset, _, table_sets = EFFECTS[effect]
    fixture.parent.mkdir(parents=True, exist_ok=True)
    command = [
        str(build / "r4k_record"),
        str(wiz),
        str(firmware / f"dsp_{image(effect, rate)}.be24.bin"),
        table_offset,
        rate,
        os.devnull,
        "--audio",
        mode,
        str(input_blocks),
        str(tail_blocks),
        str(fixture),
    ]
    for knob, value in table_sets:
        command += ["--set", knob, value]
    _, error = run(command)
    if error:
        return error
    _, error = run([str(build / "r4k_check"), str(fixture)])
    return error


def label(effect: str, rate: str, mode: str) -> str:
    return f"{effect} {rate} kHz {mode}"


def sweep(args: argparse.Namespace) -> int:
    cases = []
    for effect in args.effect:
        for rate in args.rate:
            tail_blocks = math.ceil(EFFECTS[effect][2] * rate_hz(rate) / 8)
            for mode in args.mode:
                fixture = args.out / f"{effect}-{mode}-{rate}.u24be"
                cases.append((effect, rate, mode, tail_blocks, fixture))
    with ThreadPoolExecutor(args.jobs) as workers:

        def case_error(case: tuple[str, str, str, int, Path]) -> str:
            effect, rate, mode, tail_blocks, fixture = case
            return record(
                args.build,
                args.wiz,
                args.firmware,
                effect,
                rate,
                mode,
                INPUT_BLOCKS,
                tail_blocks,
                fixture,
            )

        failed = 0
        for (effect, rate, mode, _, _), error in zip(
            cases, workers.map(case_error, cases), strict=True
        ):
            print(f"{label(effect, rate, mode)}: {error or 'matches'}", flush=True)
            failed += error != ""
    return int(failed != 0)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build" / "default")
    parser.add_argument(
        "--wiz",
        type=Path,
        default=ROOT / "reverse_engineering" / "downloads" / "R4k_v111.wiz",
    )
    parser.add_argument(
        "--firmware", type=Path, default=ROOT / "reverse_engineering" / "firmware"
    )
    parser.add_argument("--out", type=Path, default=ROOT / "build" / "audio-coverage")
    parser.add_argument("--rate", action="append", choices=RATES, default=None)
    parser.add_argument(
        "--effect", action="append", choices=tuple(EFFECTS), default=None
    )
    parser.add_argument("--mode", action="append", choices=MODES, default=None)
    parser.add_argument("--jobs", type=int, default=min(4, os.cpu_count() or 1))
    parser.add_argument(
        "--compact",
        type=Path,
        default=None,
        help="record the small tracked VSS-4 TS regression fixture instead of the sweep",
    )
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    args.rate = args.rate or list(RATES)
    args.effect = args.effect or list(EFFECTS)
    args.mode = args.mode or list(MODES)
    if args.compact is not None:
        error = record(
            args.build,
            args.wiz,
            args.firmware,
            "vss4ts",
            "48",
            "signal",
            INPUT_BLOCKS,
            256,
            args.compact,
        )
        print(f"{args.compact}: {error or 'matches'}")
        return 1 if error else 0
    return sweep(args)


if __name__ == "__main__":
    raise SystemExit(main())
