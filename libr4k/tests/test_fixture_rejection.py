"""Verify that corrupt expectations cannot pass the offline replay."""

import argparse
import os
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory


def flipped(data: bytes, offset: int) -> bytes:
    index = offset % len(data)
    return data[:index] + bytes([data[index] ^ 1]) + data[index + 1 :]


def check(checker: Path, fixtures: Path) -> None:
    with TemporaryDirectory() as directory:
        bad = Path(directory) / "corrupt.u24be"

        def rejects(data: bytes, label: str, *args: str) -> None:
            bad.write_bytes(data)
            result = subprocess.run(
                [checker, *args, bad],
                capture_output=True,
                text=True,
                timeout=15,
                check=False,
            )
            if result.returncode != 1:
                msg = f"{label}: expected a test failure, got {result.returncode}"
                raise RuntimeError(f"{msg}\n{result.stdout}{result.stderr}")

        for name in ("dvr2-edit", "vss3-preset-48", "vss4-edit"):
            data = (fixtures / f"{name}.u24be").read_bytes()
            rejects(flipped(data, -1), f"{name} last status word")
        dry = (fixtures / "reverb4-cold-dry-48.u24be").read_bytes()
        rejects(dry[:10], "truncated cold dry header")
        rejects(dry[8:], "cold dry signal marked as Kill Dry")
        coverage = (fixtures / "vss4ts-signal-48.u24be").read_bytes()
        rejects(coverage[:22], "truncated audio coverage header")
        rejects(
            coverage[:11] + b"\x00\x00\xff" + coverage[14:],
            "unknown audio coverage mode",
        )
        rejects(
            coverage[:14] + bytes(3) + coverage[17:], "zero audio coverage input length"
        )
        rejects(
            coverage[:17] + b"\xff\xff\xff" + coverage[20:],
            "oversized audio coverage tail",
        )
        rejects(coverage[:-1], "truncated audio coverage sample")
        rejects(flipped(coverage, -1), "audio coverage final sample")
        status = (fixtures / "nonlin2-status-48.u24be").read_bytes()
        rejects(status[8:], "status fixture without its stream marker")
        rejects(status[:-1], "truncated DSP status stream")
        rejects(flipped(status, -1), "incorrect final DSP status word")
        sequence = (fixtures / "reverb4-rapid.u24be").read_bytes()
        rejects(sequence[:8] + bytes(3) + sequence[11:], "empty automation sequence")
        rejects(
            sequence[:8] + b"\x00\x01\x01" + sequence[11:],
            "oversized automation sequence",
        )
        rejects(
            sequence[:11] + b"\xff\xff\xff" + sequence[14:], "invalid automation frame"
        )
        rejects(
            sequence[:14] + b"\x00\x00\x0e" + sequence[17:], "invalid automation knob"
        )
        rejects(sequence[:20], "truncated automation sequence")
        for name, prefix in (("ambiator-box-96", 0), ("ambiator-edit", 17)):
            data = (fixtures / f"{name}.u24be").read_bytes()
            rejects(flipped(data, prefix + 38), f"{name} input span")
        for name, diagnostic in (
            ("vss4-modulation", "vss4_modulation"),
            ("vss4ts-tail", "vss4ts_tail"),
        ):
            data = (fixtures / f"{name}.u24be").read_bytes()
            rejects(
                data[:8] + bytes(3), f"{name} zero cases", "--diagnostic", diagnostic
            )
        for name, diagnostic in (
            ("dvr2", "dvr2"),
            ("dvr2-tank-ramp", "dvr2_tank"),
            ("nonlin2-kernel", "nonlin2"),
            ("reverb4_engine", "reverb4_engine"),
            ("vss4-96k-fir", "vss4_resampler"),
        ):
            data = (fixtures / f"{name}.u24be").read_bytes()
            rejects(data + b"\x00", f"{name} trailing byte", "--diagnostic", diagnostic)
        rejects(
            flipped((fixtures / "nonlin2-kernel.u24be").read_bytes(), -1),
            "NonLin2 final memory hash",
            "--diagnostic",
            "nonlin2",
        )
        rejects(
            flipped((fixtures / "dvr2.u24be").read_bytes(), -1),
            "DVR2 final peak",
            "--diagnostic",
            "dvr2",
        )

        packed = fixtures / "dvr2-params.bin"
        data = packed.read_bytes()
        first_case = 16 + 70 * int.from_bytes(data[8:12], "big")
        (Path(directory) / packed.name).write_bytes(
            data[:12] + bytes([0, 0, 0, 1]) + data[16 : first_case + 16]
        )
        result = subprocess.run(
            [checker, "--diagnostic", "dvr2_params"],
            env=os.environ | {"FIXTURES": directory},
            capture_output=True,
            text=True,
            timeout=15,
            check=False,
        )
        if result.returncode != 2 or "1 cases, expected 56" not in result.stderr:
            msg = "reduced DVR2 parameter matrix was not rejected by the coverage check"
            raise RuntimeError(f"{msg}\n{result.stdout}{result.stderr}")

        packed = fixtures / "ambiator-params.bin"
        data = packed.read_bytes()
        first_case = 16 + 19 * int.from_bytes(data[8:12], "big")
        (Path(directory) / packed.name).write_bytes(
            data[:12] + bytes([0, 0, 0, 1]) + data[16 : first_case + 16]
        )
        result = subprocess.run(
            [checker, "--diagnostic", "ambiator_params"],
            env=os.environ | {"FIXTURES": directory},
            capture_output=True,
            text=True,
            timeout=15,
            check=False,
        )
        if result.returncode != 2 or "1 cases, expected 64" not in result.stderr:
            msg = "reduced Ambiator setup matrix was not rejected by the coverage check"
            raise RuntimeError(f"{msg}\n{result.stdout}{result.stderr}")

        for effect in ("ambiator", "nonlin2", "reverb4", "vss3", "vss4ts"):
            packed = fixtures / f"{effect}-params.bin"
            (Path(directory) / packed.name).write_bytes(
                flipped(packed.read_bytes(), -1)
            )
            result = subprocess.run(
                [checker, "--diagnostic", f"{effect}_params"],
                env=os.environ | {"FIXTURES": directory},
                capture_output=True,
                text=True,
                timeout=15,
                check=False,
            )
            if result.returncode != 1:
                msg = f"{effect}: corrupted packed coefficient fixture was not rejected by replay"
                raise RuntimeError(f"{msg}\n{result.stdout}{result.stderr}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checker", type=Path)
    parser.add_argument("fixtures", type=Path)
    args = parser.parse_args()
    check(args.checker.resolve(), args.fixtures)
    print(
        "Fixture rejection: corrupted audio, status, layout and diagnostic files rejected"
    )


if __name__ == "__main__":
    main()
