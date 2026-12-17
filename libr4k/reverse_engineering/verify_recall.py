# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Probe firmware tail retention after a same-effect preset recall."""

import argparse
import os
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory

from verify_presets import RATES, run

PAIRS = {
    "ambiator": ("0x0562d4", "0x0572d4"),
    "dvr2": ("0x04ee94", "0x05c914"),
    "nonlin2": ("0x063754", "0x063954"),
    "reverb4": ("0x04f094", "0x053294"),
    "vss3": ("0x04f294", "0x04f494"),
    "vss4": ("0x04ec94", "0x04f694"),
    "vss4ts": ("0x05ff14", "0x060114"),
}


def verify(build: Path, wiz: Path, firmware: Path, effect: str, rate: str) -> str:
    family = 96 if rate in {"88.2", "96"} else 48
    image = f"vss4_{family}k" if effect == "vss4" else effect
    before, after = PAIRS[effect]
    command = [
        str(build / "r4k_record"),
        str(wiz),
        str(firmware / f"dsp_{image}.be24.bin"),
        before,
        rate,
        os.devnull,
        "--recall",
        after,
    ]
    half = 8192 * 6
    try:
        with TemporaryDirectory() as directory:
            path = Path(directory) / "recall.be24"
            data = []
            for opts in ([], ["--silent"]):
                error, _ = run([*command, str(path), *opts])
                if error:
                    return error
                sample = path.read_bytes()
                if len(sample) != 2 * half:
                    return f"unexpected capture length: {len(sample)}"
                data.append(sample)
    except (OSError, subprocess.SubprocessError) as error:
        return str(error)
    excited, quiet = data
    post_recall = half + 8 * 6
    if not any(quiet[post_recall:]):
        return "no output from the common post-recall input"
    if excited[post_recall:] == quiet[post_recall:]:
        return "pre-recall input made no difference after the aperture drained"
    return ""


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--wiz", type=Path, required=True)
    parser.add_argument("--firmware", type=Path, required=True)
    args = parser.parse_args()
    cases = [(effect, rate) for effect in PAIRS for rate in RATES]
    with ThreadPoolExecutor(4) as workers:
        results = list(
            workers.map(
                lambda case: verify(args.build, args.wiz, args.firmware, *case), cases
            )
        )
    for (effect, rate), error in zip(cases, results, strict=True):
        print(f"{effect} {rate} kHz: {error or 'tail retained after mute release'}")
    if any(results):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
