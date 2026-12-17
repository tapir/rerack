# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Check every VSS-4 TS type cold and after an edit, per engine and Build."""

import argparse
import os
import struct
from concurrent.futures import ThreadPoolExecutor
from itertools import product
from pathlib import Path

from extract_wiz import ROOT, WIZ_PATH
from verify_presets import RATES, run

PRESET = 0x05FF14
VALUES = PRESET + 0x20


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build" / "default")
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument(
        "--firmware", type=Path, default=ROOT / "reverse_engineering" / "firmware"
    )
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--capture", action="store_true", help="record without replay")
    parser.add_argument(
        "--replay", action="store_true", help="replay without recording"
    )
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.capture and args.replay:
        parser.error("choose at most one of --capture and --replay")

    out = args.build / "vss4ts-types"
    out.mkdir(parents=True, exist_ok=True)
    original = args.wiz.read_bytes() if not args.replay else b""

    def verify(case: tuple[str, int, int, int, bool]) -> str:
        rate, engine, build, reverb_type, live = case
        mode = "edit" if live else "cold"
        name = f"{rate}-{engine}-{build}-{reverb_type}-{mode}"
        fixture = out / f"{name}.u24be"
        wiz = out / f"{name}.wiz"
        if not args.replay:
            data = bytearray(original)
            initial = reverb_type
            if live:
                initial = 2 * engine
                if initial == reverb_type:
                    initial = 2 - initial
            struct.pack_into(">hh", data, VALUES + 40 * engine, initial, build)
            wiz.write_bytes(data)
            action = (
                ["--edit", str(20 * engine), str(reverb_type)]
                if live
                else ["--settled"]
            )
            error, _ = run(
                [
                    str(args.build / "r4k_record"),
                    str(wiz),
                    str(args.firmware / "dsp_vss4ts.be24.bin"),
                    hex(PRESET),
                    rate,
                    os.devnull,
                    *action,
                    str(fixture),
                ]
            )
            wiz.unlink()
            if error:
                return f"{name}: {error}"
        if not args.capture:
            error, _ = run([str(args.build / "r4k_check"), str(fixture)])
            if error:
                return f"{name}: {error}"
        return ""

    cases = list(product(RATES, range(2), range(2), range(8), (False, True)))
    with ThreadPoolExecutor(args.jobs) as pool:
        errors = [error for error in pool.map(verify, cases) if error]
    for error in errors:
        print(error)
    result = "recorded" if args.capture else "bit-exact"
    print(f"VSS-4 TS: {len(cases) - len(errors)}/{len(cases)} cases {result}")
    if errors:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
