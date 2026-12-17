#!/usr/bin/env python3
"""Build the DP/4 Ghidra project from the HD6303 OS image with PyGhidra.

Imports `firmware/os_8000.bin` as one raw-binary program at CPU address 0x8000 in
the HD6301 language, seeds disassembly from `seeds.csv`, creates entry points from
`entrypoints.csv`, runs Ghidra analysis and exports the function, call, memory
block and instruction tables to `ghidra_analysis/`. Standalone PyGhidra only: no
Java scripts and no analyzeHeadless.

With `--prepare DIR` it only copies the image and writes an import guide for the
Ghidra GUI, and needs no PyGhidra.
"""

import argparse
import csv
import sys
import time
from pathlib import Path

RE_ROOT = Path(__file__).resolve().parent
# reverse_engineering/ghidra is the project directory, and PyGhidra only drops the
# working directory from sys.path. With this file's directory on the path, the import
# system resolves `ghidra` to that directory and startup dies on import recursion.
for _entry in list(sys.path):
    if Path(_entry or ".").resolve() == RE_ROOT:
        sys.path.remove(_entry)

PROJECT_DIR = RE_ROOT / "ghidra"
ANALYSIS_DIR = RE_ROOT / "ghidra_analysis"
SEEDS = RE_ROOT / "seeds.csv"
ENTRYPOINTS = RE_ROOT / "entrypoints.csv"
DEFAULT_FIRMWARE = RE_ROOT / "firmware"

OS_RECORD = "os_8000.bin"
BASE = 0x8000
IMAGE_BYTES = 0x8000
BLOCK = "os"
PROGRAM_NAME = "dp4_os"
PROGRAM_PATH = f"/{PROGRAM_NAME}"

LOADER = "BinaryLoader"
# Ghidra-Rare's HC11 module, the closest match for the HD6303; its addresses are
# CPU byte addresses, so the workspace CSVs apply unchanged.
LANGUAGE = "HD6301:BE:16:default"
JDK_OPTIONS = ("--enable-final-field-mutation=ALL-UNNAMED",)
DEFAULT_PROJECT = "DP4"
DEFAULT_GHIDRA = Path("/opt/ghidra")
DEFAULT_ANALYSIS_TIMEOUT = 900


def read_image(firmware: Path) -> bytes:
    """The 32 KiB OS image, checked against the manifest's load address."""
    path = firmware / OS_RECORD
    manifest = firmware / "manifest.csv"
    if not path.is_file() or not manifest.is_file():
        raise SystemExit(f"missing firmware image {path}; run make ghidra-prepare")
    blob = path.read_bytes()
    if len(blob) != IMAGE_BYTES:
        raise SystemExit(f"{path}: {len(blob)} bytes, the OS image is {IMAGE_BYTES}")
    with manifest.open(newline="") as fh:
        rows = {row["filename"]: row for row in csv.DictReader(fh)}
    row = rows.get(OS_RECORD)
    if row is None or int(row["address"], 16) != BASE:
        raise SystemExit(f"{manifest}: {OS_RECORD} must load at {BASE:#06x}")
    return blob


def parse_address(text: str, source: Path) -> int:
    """CPU byte address from a CSV cell, `0x`-prefixed hex or plain decimal."""
    try:
        return int(text.strip(), 0)
    except ValueError:
        raise SystemExit(f"{source}: {text!r} is not an address") from None


def read_seeds() -> list[int]:
    """CPU byte addresses, in file order and without repeats."""
    if not SEEDS.is_file():
        raise SystemExit(f"missing {SEEDS}; run make ghidra-prepare")
    seeds: list[int] = []
    seen: set[int] = set()
    with SEEDS.open(newline="") as fh:
        for row in csv.DictReader(fh):
            if not row.get("address"):
                continue
            address = parse_address(row["address"], SEEDS)
            if address not in seen:
                seen.add(address)
                seeds.append(address)
    return seeds


def read_entrypoints() -> list[tuple[str, int]]:
    """(name, CPU byte address) in file order; stage and region columns are ignored."""
    if not ENTRYPOINTS.is_file():
        raise SystemExit(f"missing {ENTRYPOINTS}; run make ghidra-prepare")
    entries: list[tuple[str, int]] = []
    with ENTRYPOINTS.open(newline="") as fh:
        for row in csv.DictReader(fh):
            if not row.get("name") or not row.get("address"):
                continue
            entries.append((row["name"], parse_address(row["address"], ENTRYPOINTS)))
    return entries


def setup_program(program, seeds: list[int], entries: list[tuple[str, int]]) -> None:
    import pyghidra
    from ghidra.program.flatapi import FlatProgramAPI
    from ghidra.program.model.symbol import SourceType

    default_space = program.getAddressFactory().getDefaultAddressSpace()
    listing = program.getListing()
    functions = program.getFunctionManager()

    def cpu(address: int):
        # This language's addresses are CPU byte offsets; no word scaling.
        return default_space.getAddress(address)

    with pyghidra.transaction(program, f"Set up {PROGRAM_NAME}"):
        blocks = program.getMemory().getBlocks()
        if not blocks:
            raise SystemExit(f"{PROGRAM_NAME}: the import produced no memory block")
        os_blocks = [b for b in blocks if b.getName() == BLOCK]
        if (
            len(os_blocks) != 1
            or os_blocks[0].getStart().getOffset() != BASE
            or os_blocks[0].getEnd().getOffset() != BASE + IMAGE_BYTES - 1
        ):
            raise SystemExit(
                f"{PROGRAM_NAME}: expected one {BLOCK} block at "
                f"${BASE:04X}..${BASE + IMAGE_BYTES - 1:04X}, "
                f"got {[(b.getName(), str(b.getStart()), str(b.getEnd())) for b in blocks]}"
            )
        block = os_blocks[0]
        block.setExecute(True)
        block.setComment(
            f"HD6303 OS v1.15 at CPU ${BASE:04X}..${BASE + IMAGE_BYTES - 1:04X}"
        )

        api = FlatProgramAPI(program)
        api.createLabel(cpu(BASE), BLOCK, True, SourceType.USER_DEFINED)

        for address in seeds:
            api.disassemble(cpu(address))

        for name, address in entries:
            point = cpu(address)
            api.createLabel(point, name, True, SourceType.USER_DEFINED)
            api.addEntryPoint(point)
            api.disassemble(point)
            # Several vector names share one address; only the first may create the
            # function there.
            if (
                listing.getInstructionAt(point) is not None
                and functions.getFunctionAt(point) is None
            ):
                api.createFunction(point, name)


def analyze_program(program, timeout: int) -> float:
    import pyghidra

    started = time.monotonic()
    pyghidra.analyze(program, pyghidra.task_monitor(timeout))
    elapsed = time.monotonic() - started
    if elapsed >= timeout:
        raise SystemExit(
            f"{program.getName()}: analysis hit the {timeout}s timeout and is "
            "incomplete; raise --analysis-timeout and rebuild"
        )
    return elapsed


def export_program(program, outdir: Path) -> None:
    import pyghidra

    name = program.getName()
    monitor = pyghidra.task_monitor()
    memory = program.getMemory()
    listing = program.getListing()
    functions = program.getFunctionManager()
    edges = [
        (
            function,
            # Ghidra returns callees from an identity-hashed HashSet, so sort for a
            # reproducible export.
            sorted(
                function.getCalledFunctions(monitor),
                key=lambda target: target.getEntryPoint().getOffset(),
            ),
        )
        for function in functions.getFunctions(True)
    ]

    with (outdir / f"{name}_functions.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("address", "name", "body_bytes", "callers", "callees"))
        for function, callees in edges:
            writer.writerow(
                (
                    function.getEntryPoint(),
                    function.getName(),
                    function.getBody().getNumAddresses(),
                    len(function.getCallingFunctions(monitor)),
                    len(callees),
                )
            )

    with (outdir / f"{name}_calls.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("caller", "caller_name", "target", "target_name"))
        for function, callees in edges:
            for target in callees:
                writer.writerow(
                    (
                        function.getEntryPoint(),
                        function.getName(),
                        target.getEntryPoint(),
                        target.getName(),
                    )
                )

    counts: dict[str, int] = {}
    for instruction in listing.getInstructions(True):
        block = memory.getBlock(instruction.getAddress())
        key = block.getName() if block is not None else "unmapped"
        counts[key] = counts.get(key, 0) + 1

    lines = [
        f"program={name}",
        f"domain_file={program.getDomainFile().getName()}",
        f"instructions={listing.getNumInstructions()}",
        f"functions={functions.getFunctionCount()}",
    ]
    for block in memory.getBlocks():
        execute = "true" if block.isExecute() else "false"
        lines.append(
            f"block={block.getName()},{block.getStart()},{block.getEnd()},"
            f"execute={execute},instructions={counts.get(block.getName(), 0)}"
        )
    (outdir / f"{name}_info.txt").write_text("\n".join(lines) + "\n")


def import_program(project, data: bytes) -> None:
    import jpype
    import pyghidra

    results = (
        pyghidra.program_loader()
        .project(project)
        .source(jpype.JArray(jpype.JByte)(data))
        .name(PROGRAM_NAME)
        .loaders(LOADER)
        .language(LANGUAGE)
        .addLoaderArg("-loader-baseAddr", hex(BASE))
        .addLoaderArg("-loader-blockName", BLOCK)
        .load()
    )
    results.save(pyghidra.task_monitor())


def report(program, seed_count: int, elapsed: float) -> None:
    print(
        f"{PROGRAM_NAME}: blocks={len(program.getMemory().getBlocks())} "
        f"instructions={program.getListing().getNumInstructions()} "
        f"functions={program.getFunctionManager().getFunctionCount()} "
        f"seeds={seed_count} analysis={elapsed:.1f}s"
    )


def parse_args() -> argparse.Namespace:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("project", nargs="?", default=DEFAULT_PROJECT)
    ap.add_argument("--ghidra", type=Path, default=DEFAULT_GHIDRA)
    ap.add_argument("--firmware", type=Path, default=DEFAULT_FIRMWARE)
    ap.add_argument("--analysis-timeout", type=int, default=DEFAULT_ANALYSIS_TIMEOUT)
    ap.add_argument(
        "--prepare",
        type=Path,
        metavar="DIR",
        help="copy the image and an import list to DIR for the Ghidra GUI, and stop",
    )
    return ap.parse_args()


IMPORT_GUIDE = f"""\
The DP/4 OS as a raw binary, for importing by hand in the Ghidra GUI.

Import {OS_RECORD} with File > Import File: format Raw Binary, language
{LANGUAGE}, base address {BASE:#06x}, block name {BLOCK}. It holds the whole
HD6303 OS v1.15 at CPU ${BASE:04X}..${BASE + IMAGE_BYTES - 1:04X} in one block,
and Ghidra addresses equal CPU byte addresses, so the addresses in seeds.csv
and entrypoints.csv apply unchanged. build_ghidra.py builds the same program
with seeds, entry points, analysis and exports.

"""


def prepare(firmware: Path, outdir: Path) -> int:
    data = read_image(firmware)
    outdir.mkdir(parents=True, exist_ok=True)
    (outdir / OS_RECORD).write_bytes(data)
    (outdir / "IMPORT.txt").write_text(IMPORT_GUIDE)
    print(f"{OS_RECORD} and IMPORT.txt written to {outdir}")
    return 0


def main() -> int:
    args = parse_args()
    if args.prepare is not None:
        return prepare(args.firmware, args.prepare)

    import pyghidra

    gpr = PROJECT_DIR / f"{args.project}.gpr"
    rep = PROJECT_DIR / f"{args.project}.rep"
    if gpr.exists() or rep.exists():
        raise SystemExit(
            f"refusing to overwrite the existing project {args.project} in "
            f"{PROJECT_DIR}; pick another name"
        )
    if not args.ghidra.is_dir():
        raise SystemExit(f"Ghidra install directory not found: {args.ghidra}")

    data = read_image(args.firmware)
    seeds = read_seeds()
    entries = read_entrypoints()

    PROJECT_DIR.mkdir(parents=True, exist_ok=True)
    ANALYSIS_DIR.mkdir(parents=True, exist_ok=True)

    launcher = pyghidra.HeadlessPyGhidraLauncher(install_dir=args.ghidra)
    launcher.add_vmargs(*JDK_OPTIONS)
    launcher.start()

    project = pyghidra.open_project(PROJECT_DIR, args.project, create=True)
    try:
        import_program(project, data)
        print(f"imported {PROGRAM_NAME} from {args.firmware / OS_RECORD}")

        with pyghidra.program_context(project, PROGRAM_PATH) as program:
            setup_program(program, seeds, entries)
            elapsed = analyze_program(program, args.analysis_timeout)
            if program.getListing().getNumInstructions() < 1000:
                raise SystemExit(
                    f"{PROGRAM_NAME}: analysis produced fewer than 1000 instructions; "
                    "check the raw-loader base address and HD6301 extension"
                )
            if program.getFunctionManager().getFunctionCount() == 0:
                raise SystemExit(f"{PROGRAM_NAME}: analysis produced no functions")
            program.save("DP/4 OS analysis", pyghidra.task_monitor())
            report(program, len(seeds), elapsed)
            export_program(program, ANALYSIS_DIR)
            print(f"  exported to {ANALYSIS_DIR}")
    finally:
        project.close()
        # Ghidra's create path does not release the project lock on close, which makes
        # the GUI ask to break a lock nobody holds. The files are advisory only.
        for leftover in (gpr.with_suffix(".lock"), gpr.with_suffix(".lock~")):
            leftover.unlink(missing_ok=True)

    print(f"project written to {PROJECT_DIR}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
