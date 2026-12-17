# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Verify factory presets at each nominal sample rate."""

import argparse
import os
import re
import subprocess
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory

from build_workspace import preset_rows
from extract_wiz import ROOT, WIZ_PATH

EFFECTS = ("ambiator", "dvr2", "nonlin2", "reverb4", "vss3", "vss4", "vss4ts")
RATES = ("44.1", "48", "88.2", "96")


def run(args: list[str], *, capture: bool = False) -> tuple[str, str]:
    try:
        result = subprocess.run(
            args,
            stdout=subprocess.PIPE if capture else subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            text=True,
            timeout=30,
            check=False,
        )
    except (OSError, subprocess.SubprocessError) as error:
        return str(error), ""
    if result.returncode != 0:
        return result.stderr.strip() or f"exit status {result.returncode}", ""
    if capture:
        match = re.search(r"^wet hash ([0-9a-f]{16})$", result.stdout, re.MULTILINE)
        if match is None:
            return "recorder did not report a wet hash", ""
        return "", match[1]
    return "", ""


def first_audio_block(data: bytes, algorithm: str) -> bytes:
    streams = 4 if algorithm in {"dvr2", "vss3", "vss4"} else 2
    frames = 16384 if algorithm == "ambiator" else 32768
    stride = streams * 3
    audio = data[-frames * stride :]
    return b"".join(audio[i * stride : i * stride + 6] for i in range(8))


def verify(
    build: Path,
    wiz: Path,
    firmware: Path,
    case: tuple[str, str, str, str],
    *,
    native: bool,
    stress: bool,
    control: bool,
) -> str:
    algorithm, name, offset, rate = case
    family = 96 if rate in {"88.2", "96"} else 48
    image = f"vss4_{family}k" if algorithm == "vss4" else algorithm
    command = [
        str(build / "r4k_record"),
        str(wiz),
        str(firmware / f"dsp_{image}.be24.bin"),
        offset,
        rate,
        os.devnull,
    ]
    aperture = ["--stress" if stress else "--settled"]
    label = f"{algorithm} {rate} kHz {name}"
    try:
        with TemporaryDirectory() as directory:
            fixture = Path(directory) / "preset.u24be"
            silent = Path(directory) / "silent.u24be"
            stimulus = (
                command + aperture + [str(fixture)] if native or control else command
            )
            error, signal = run(stimulus, capture=control)
            if error:
                return f"{label}: {error}"
            if native:
                error, _ = run([str(build / "r4k_check"), str(fixture)])
                if error:
                    return f"{label}: {error}"
            if control:
                error, baseline = run(
                    command + aperture + ["--silent", str(silent)], capture=True
                )
                if error:
                    return f"{label}: {error}"
                if signal == baseline:
                    return f"{label}: wet output does not depend on the input"
                actual = first_audio_block(fixture.read_bytes(), algorithm)
                quiet = first_audio_block(silent.read_bytes(), algorithm)
                if actual != quiet:
                    return (
                        f"{label}: input changes output before the eight-frame latency"
                    )
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        return f"{label}: {error}"
    return ""


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build" / "default")
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument(
        "--firmware", type=Path, default=ROOT / "reverse_engineering" / "firmware"
    )
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument(
        "--rate", action="append", choices=RATES, help="limit to a nominal rate"
    )
    parser.add_argument(
        "--offset", action="append", help="limit to a WIZ preset offset"
    )
    parser.add_argument(
        "--stress", action="store_true", help="use full-scale noise instead of impulses"
    )
    parser.add_argument(
        "--effect", action="append", choices=EFFECTS, help="limit to an effect"
    )
    parser.add_argument(
        "--capture-only",
        action="store_true",
        help="check firmware wet output without native replay",
    )
    parser.add_argument(
        "--control",
        action="store_true",
        help="verify latency and input-dependent wet output against a silent control",
    )
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.stress and args.capture_only:
        parser.error("--stress requires native replay")
    effects = args.effect or EFFECTS
    build = args.build.resolve()
    programs = [build / "r4k_record"]
    if not args.capture_only:
        programs.append(build / "r4k_check")
    for program in programs:
        if not program.is_file() or not os.access(program, os.X_OK):
            parser.error(f"missing executable: {program}")
    wiz = args.wiz.resolve()
    cases = [
        (algorithm, name, offset, rate)
        for _, _, name, algorithm, offset in preset_rows(wiz.read_bytes())
        if algorithm in effects and (not args.offset or offset in args.offset)
        for rate in args.rate or RATES
    ]
    if not cases:
        parser.error("no presets selected")
    passed: Counter[str] = Counter()
    failed = 0
    with ThreadPoolExecutor(args.jobs) as workers:
        results = workers.map(
            lambda case: verify(
                build,
                wiz,
                args.firmware.resolve(),
                case,
                native=not args.capture_only,
                stress=args.stress,
                control=args.control,
            ),
            cases,
        )
        for case, error in zip(cases, results, strict=True):
            if error:
                print(error, flush=True)
                failed += 1
            else:
                passed[case[0]] += 1
    suffix = "nonzero wet captures" if args.capture_only else "bit-exact"
    if args.control:
        suffix += ", input-dependent"
    for algorithm, count in sorted(passed.items()):
        print(f"{algorithm}: {count} {suffix}")
    if failed:
        parser.exit(
            1, f"{failed} of {len(cases)} preset and rate combinations failed\n"
        )


if __name__ == "__main__":
    main()
