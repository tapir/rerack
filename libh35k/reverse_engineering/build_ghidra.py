#!/usr/bin/env python3
"""Build the H3500 Ghidra project from the firmware records with PyGhidra.

Creates one program for the fixed OS view and one program per 6809 code page,
each page program also holding the OS view and RAM at the addresses the CPU sees.
Seeds and entry points come from `seeds.csv` and `entrypoints.csv`; page programs
without known entry points are disassembled as a marked linear sweep. Analysis
results are exported to `ghidra_analysis/`. PyGhidra only: no Java scripts and no
analyzeHeadless.
"""

import argparse
import csv
import hashlib
import sys
import time
from dataclasses import dataclass
from pathlib import Path
from typing import NamedTuple

RE_ROOT = Path(__file__).resolve().parent
# reverse_engineering/ghidra is the project directory, and PyGhidra only drops the
# working directory from sys.path. With this file's directory on the path, the import
# system resolves `ghidra` to that directory and startup dies on import recursion.
for _entry in list(sys.path):
    if Path(_entry or ".").resolve() == RE_ROOT:
        sys.path.remove(_entry)

PROJECT_DIR = RE_ROOT / "ghidra"
ANALYSIS_DIR = RE_ROOT / "ghidra_analysis"
DEFAULT_FIRMWARE = RE_ROOT / "firmware"
DEFAULT_PROJECT = "H3500"
DEFAULT_GHIDRA = Path("/opt/ghidra")
DEFAULT_ANALYSIS_TIMEOUT = 900

LOADER = "BinaryLoader"
LANGUAGE = "6809:BE:16:default"
DSP_LANGUAGE = "TMS320C1x:BE:16:default"
JDK_OPTIONS = ("--enable-final-field-mutation=ALL-UNNAMED",)

OS_RECORD = "rom1_00000_os.bin"
OS_BASE = 0x8000
OS_SIZE = 0x8000
RAM_START = 0x6000
RAM_SIZE = 0x2000
PAGE_SIZE = 0x4000

VECTOR_SLOTS = (
    ("swi3", 0xFFF2),
    ("swi2", 0xFFF4),
    ("firq", 0xFFF6),
    ("irq", 0xFFF8),
    ("swi", 0xFFFA),
    ("nmi", 0xFFFC),
    ("reset", 0xFFFE),
)

# Instructions reported per OS program in its _info.txt.
OS_KEY_ADDRESSES = (0x8400, 0x88D6, 0xFA20, 0xFA3A)


class Row(NamedTuple):
    filename: str
    size: int
    sha256: str
    processor: str
    kind: str
    cpu_address: int | None
    tag: int | None
    segment_offset: int | None
    length: int | None


@dataclass(frozen=True)
class Spec:
    name: str
    record: str
    os: bool
    dsp: bool = False
    cpu_address: int = 0


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def read_manifest(firmware: Path) -> list[Row]:
    path = firmware / "manifest.csv"
    if not path.is_file():
        raise SystemExit(f"missing {path}; run make firmware")
    rows = []
    with path.open(newline="") as fh:
        for row in csv.DictReader(fh):
            rows.append(
                Row(
                    row["filename"],
                    int(row["size"]),
                    row["sha256"],
                    row["processor"],
                    row["kind"],
                    (int(row["cpu_address"], 0) if row["cpu_address"] else None),
                    int(row["tag"], 0) if row["tag"] else None,
                    (int(row["segment_offset"], 0) if row["segment_offset"] else None),
                    int(row["length"]) if row["length"] else None,
                )
            )
    return rows


def read_record(firmware: Path, row: Row) -> bytes:
    path = firmware / row.filename
    if not path.is_file():
        raise SystemExit(f"missing firmware record {path}")
    data = path.read_bytes()
    if len(data) != row.size:
        raise SystemExit(f"{row.filename}: {len(data)} bytes, manifest {row.size}")
    if sha256(data) != row.sha256:
        raise SystemExit(f"{row.filename}: SHA-256 does not match the manifest")
    return data


def build_specs(rows: list[Row]) -> list[Spec]:
    os_rows = [row for row in rows if row.kind == "os"]
    if len(os_rows) != 1:
        raise SystemExit(f"manifest has {len(os_rows)} os records, expected one")
    specs = [Spec("os", os_rows[0].filename, True)]
    specs += [
        Spec(row.filename.removesuffix(".bin"), row.filename, False)
        for row in rows
        if row.tag is None and row.processor == "6809" and row.kind == "code"
    ]
    return specs


def read_seeds() -> dict[str, list[tuple[int, str]]]:
    seeds: dict[str, list[tuple[int, str]]] = {}
    with (RE_ROOT / "seeds.csv").open(newline="") as fh:
        for row in csv.DictReader(fh):
            seeds.setdefault(row["record"], []).append(
                (int(row["address"], 0), row["kind"])
            )
    return seeds


def read_entrypoints() -> dict[str, list[tuple[str, int]]]:
    entries: dict[str, list[tuple[str, int]]] = {}
    with (RE_ROOT / "entrypoints.csv").open(newline="") as fh:
        for row in csv.DictReader(fh):
            entries.setdefault(row["record"], []).append(
                (row["kind"], int(row["address"], 0))
            )
    return entries


def language_available(language: str) -> bool:
    from ghidra.program.model.lang import LanguageID, LanguageNotFoundException
    from ghidra.program.util import DefaultLanguageService

    try:
        DefaultLanguageService.getLanguageService().getLanguage(LanguageID(language))
    except LanguageNotFoundException:
        return False
    return True


def import_program(project, name: str, data: bytes, language: str = LANGUAGE) -> None:
    import jpype
    import pyghidra

    results = (
        pyghidra.program_loader()
        .project(project)
        .source(jpype.JArray(jpype.JByte)(data))
        .name(f"{name}.bin")
        .loaders(LOADER)
        .language(language)
        .load()
    )
    results.save(pyghidra.task_monitor())


def add_entry(api, listing, space, name: str, address: int) -> None:
    from ghidra.program.model.symbol import SourceType

    point = space.getAddress(address)
    api.createLabel(point, name, True, SourceType.USER_DEFINED)
    api.addEntryPoint(point)
    api.disassemble(point)
    if listing.getInstructionAt(point) is not None:
        api.createFunction(point, name)


def setup_os(program, os_data: bytes, seeds: list[tuple[int, str]], entries):
    import pyghidra
    from ghidra.program.flatapi import FlatProgramAPI
    from ghidra.program.model.symbol import SourceType

    space = program.getAddressFactory().getDefaultAddressSpace()
    memory = program.getMemory()
    monitor = pyghidra.task_monitor()

    with pyghidra.transaction(program, "Set up os"):
        program.setName("os")
        block = memory.getBlocks()[0]
        block.setName("os")
        block.setExecute(True)
        block.setRead(True)
        block.setWrite(False)
        memory.moveBlock(block, space.getAddress(OS_BASE), monitor)

        ram = memory.createUninitializedBlock(
            "ram", space.getAddress(RAM_START), RAM_SIZE, False
        )
        ram.setRead(True)
        ram.setWrite(True)

        api = FlatProgramAPI(program)
        listing = program.getListing()
        for name, address in VECTOR_SLOTS:
            api.createLabel(
                space.getAddress(address),
                f"vector_{name}",
                True,
                SourceType.USER_DEFINED,
            )

        for kind, address in entries:
            if not OS_BASE <= address < OS_BASE + OS_SIZE:
                continue
            add_entry(api, listing, space, kind, address)

        for address, kind in seeds:
            if kind == "linear_sweep":
                continue
            api.disassemble(space.getAddress(address))


def page_code_ranges(rows: list[Row], filename: str) -> list[tuple[int, int]]:
    ranges = []
    for row in rows:
        if (
            row.filename == filename
            and row.tag is not None
            and row.kind == "code"
            and row.segment_offset is not None
            and row.length is not None
        ):
            start = row.segment_offset + 8
            ranges.append((start, row.segment_offset + row.length - 1))
    return ranges


def setup_page(program, spec: Spec, os_data: bytes, seeds, entries, code_ranges):
    import jpype
    import pyghidra
    from ghidra.program.disassemble import Disassembler
    from ghidra.program.flatapi import FlatProgramAPI
    from ghidra.program.model.address import AddressSet
    from java.io import ByteArrayInputStream

    space = program.getAddressFactory().getDefaultAddressSpace()
    memory = program.getMemory()
    monitor = pyghidra.task_monitor()
    linear = any(kind == "linear_sweep" for _, kind in seeds)

    with pyghidra.transaction(program, f"Set up {spec.name}"):
        program.setName(spec.name)
        block = memory.getBlocks()[0]
        block.setName(spec.name)
        block.setExecute(True)
        block.setRead(True)
        block.setWrite(False)
        block.setComment(
            f"H3500 code page {spec.record}"
            + ("; linear sweep, unverified" if linear else "")
        )

        os_block = memory.createInitializedBlock(
            "os",
            space.getAddress(OS_BASE),
            ByteArrayInputStream(jpype.JArray(jpype.JByte)(os_data)),
            len(os_data),
            monitor,
            False,
        )
        os_block.setExecute(True)
        os_block.setRead(True)
        os_block.setWrite(False)

        ram = memory.createUninitializedBlock(
            "ram", space.getAddress(RAM_START), RAM_SIZE, False
        )
        ram.setRead(True)
        ram.setWrite(True)

        api = FlatProgramAPI(program)
        listing = program.getListing()
        if code_ranges:
            addresses = AddressSet()
            for start, end in code_ranges:
                addresses.addRange(space.getAddress(start), space.getAddress(end))
            Disassembler.getDisassembler(program, monitor, None).disassemble(
                addresses, addresses, False
            )
        elif linear:
            addresses = AddressSet(space.getAddress(0), space.getAddress(PAGE_SIZE - 1))
            Disassembler.getDisassembler(program, monitor, None).disassemble(
                addresses, addresses, False
            )
        for address, kind in seeds:
            if kind != "linear_sweep":
                api.disassemble(space.getAddress(address))
        for kind, address in entries:
            add_entry(api, listing, space, kind, address)


def setup_dsp(program, spec: Spec) -> None:
    import pyghidra
    from ghidra.program.disassemble import Disassembler
    from ghidra.program.model.address import AddressSet

    space = program.getAddressFactory().getDefaultAddressSpace()
    memory = program.getMemory()
    monitor = pyghidra.task_monitor()
    unit = space.getAddressableUnitSize()

    with pyghidra.transaction(program, f"Set up {spec.name}"):
        program.setName(spec.name)
        block = memory.getBlocks()[0]
        block.setName(spec.name)
        block.setExecute(True)
        block.setRead(True)
        block.setWrite(False)
        target = space.getAddress(spec.cpu_address * unit)
        if block.getStart() != target:
            memory.moveBlock(block, target, monitor)
        addresses = AddressSet(block.getStart(), block.getEnd())
        Disassembler.getDisassembler(program, monitor, None).disassemble(
            addresses, addresses, False
        )


def analyze_program(program, timeout: int) -> float:
    import pyghidra

    started = time.monotonic()
    pyghidra.analyze(program, pyghidra.task_monitor(timeout))
    elapsed = time.monotonic() - started
    if elapsed >= timeout:
        raise SystemExit(
            f"{program.getName()}: analysis hit the {timeout}s timeout; "
            "raise --analysis-timeout and rebuild"
        )
    return elapsed


def export_program(program, spec: Spec, outdir: Path) -> None:
    import pyghidra

    space = program.getAddressFactory().getDefaultAddressSpace()
    name = program.getName()
    monitor = pyghidra.task_monitor()
    listing = program.getListing()
    functions = program.getFunctionManager()
    edges = [
        (
            function,
            sorted(
                function.getCalledFunctions(monitor),
                key=lambda target: target.getEntryPoint().getOffset(),
            ),
        )
        for function in functions.getFunctions(True)
    ]

    with (outdir / f"{name}_functions.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("address", "name", "body_addresses", "callers", "callees"))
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

    lines = [
        f"program={name}",
        f"record={spec.record}",
        f"domain_file={program.getDomainFile().getName()}",
        f"instructions={listing.getNumInstructions()}",
        f"functions={functions.getFunctionCount()}",
    ]
    for block in program.getMemory().getBlocks():
        lines.append(
            f"block={block.getName()},{block.getStart()},{block.getEnd()},"
            f"execute={str(block.isExecute()).lower()},"
            f"initialized={str(block.isInitialized()).lower()}"
        )
    if spec.os:
        for value in OS_KEY_ADDRESSES:
            address = space.getAddress(value)
            instruction = listing.getInstructionAt(address)
            if instruction is not None:
                lines.append(f"instruction={address},{instruction}")
    (outdir / f"{name}_info.txt").write_text("\n".join(lines) + "\n")


def report(program, spec: Spec, seed_count: int, elapsed: float) -> None:
    print(
        f"{spec.name}: blocks={len(program.getMemory().getBlocks())} "
        f"instructions={program.getListing().getNumInstructions()} "
        f"functions={program.getFunctionManager().getFunctionCount()} "
        f"seeds={seed_count} analysis={elapsed:.1f}s"
    )


def build_dsp_programs(project, rows: list[Row], firmware: Path, outdir: Path) -> None:
    dsp_rows = [
        row
        for row in rows
        if row.processor == "tms32010" and row.kind in ("dsp-program", "boot-prom")
    ]
    if not dsp_rows:
        print("TMS32010: no DSP program records in the manifest")
        return
    if not language_available(DSP_LANGUAGE):
        print(
            f"SKIP TMS32010 programs: language {DSP_LANGUAGE} is not installed; "
            "see reverse_engineering/README.md"
        )
        return
    import pyghidra

    seen = set()
    for row in dsp_rows:
        if row.sha256 in seen:
            continue
        seen.add(row.sha256)
        name = row.filename.removesuffix(".bin")
        spec = Spec(name, row.filename, False, True, row.cpu_address or 0)
        import_program(project, name, read_record(firmware, row), DSP_LANGUAGE)
        with pyghidra.program_context(project, f"/{name}.bin") as program:
            setup_dsp(program, spec)
            elapsed = analyze_program(program, DEFAULT_ANALYSIS_TIMEOUT)
            program.save(f"H3500 {name} analysis", pyghidra.task_monitor())
            export_program(program, spec, outdir)
            report(program, spec, 0, elapsed)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("project", nargs="?", default=DEFAULT_PROJECT)
    parser.add_argument("--ghidra", type=Path, default=DEFAULT_GHIDRA)
    parser.add_argument("--firmware", type=Path, default=DEFAULT_FIRMWARE)
    parser.add_argument(
        "--analysis-timeout", type=int, default=DEFAULT_ANALYSIS_TIMEOUT
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()

    gpr = PROJECT_DIR / f"{args.project}.gpr"
    rep = PROJECT_DIR / f"{args.project}.rep"
    if gpr.exists() or rep.exists():
        raise SystemExit(
            f"refusing to overwrite the existing project {args.project} in "
            f"{PROJECT_DIR}; pick another name"
        )
    if not args.ghidra.is_dir():
        raise SystemExit(f"Ghidra install directory not found: {args.ghidra}")

    rows = read_manifest(args.firmware)
    for row in rows:
        if row.kind in ("empty", "fill"):
            continue
        if row.tag is not None and row.kind != "dsp-program":
            continue
        read_record(args.firmware, row)
    specs = build_specs(rows)
    os_bytes = read_record(args.firmware, next(row for row in rows if row.kind == "os"))
    seeds = read_seeds()
    entries = read_entrypoints()

    import pyghidra

    PROJECT_DIR.mkdir(parents=True, exist_ok=True)
    ANALYSIS_DIR.mkdir(parents=True, exist_ok=True)

    launcher = pyghidra.HeadlessPyGhidraLauncher(install_dir=args.ghidra)
    launcher.add_vmargs(*JDK_OPTIONS)
    launcher.start()

    project = pyghidra.open_project(PROJECT_DIR, args.project, create=True)
    try:
        for spec in specs:
            data = (
                os_bytes
                if spec.os
                else read_record(
                    args.firmware,
                    next(row for row in rows if row.filename == spec.record),
                )
            )
            import_program(project, spec.name, data)
            print(f"imported {spec.name} from {spec.record}")

        for spec in specs:
            with pyghidra.program_context(project, f"/{spec.name}.bin") as program:
                seed_key = spec.record.removesuffix(".bin")
                record_seeds = seeds.get(seed_key, [])
                record_entries = entries.get(seed_key, [])
                if spec.os:
                    setup_os(program, os_bytes, record_seeds, record_entries)
                else:
                    setup_page(
                        program,
                        spec,
                        os_bytes,
                        record_seeds,
                        record_entries,
                        page_code_ranges(rows, spec.record),
                    )
                elapsed = analyze_program(program, args.analysis_timeout)
                program.save(f"H3500 {spec.name} analysis", pyghidra.task_monitor())
                report(program, spec, len(record_seeds), elapsed)
                export_program(program, spec, ANALYSIS_DIR)

        build_dsp_programs(project, rows, args.firmware, ANALYSIS_DIR)
    finally:
        project.close()
        # Ghidra's create path leaves advisory lock files after close.
        for leftover in (gpr.with_suffix(".lock"), gpr.with_suffix(".lock~")):
            leftover.unlink(missing_ok=True)

    print(f"project written to {PROJECT_DIR}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
