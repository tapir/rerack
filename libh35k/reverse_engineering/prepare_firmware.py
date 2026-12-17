#!/usr/bin/env python3
"""Download Eventide's H3500 firmware set and both manuals, then split the ROMs.

The repository holds neither Eventide's files nor any analysis output that carries
their bytes. This script downloads the firmware set's zip, the user's manual and the
H3000 service manual into `downloads/`, checking each against its size and SHA-256,
extracts the twelve chip images into `firmware/`, checks their checksums and cuts
the ROMs into 16 KiB page files and page segments there, with the `manifest.csv` and
`checksums.csv` the other tools read. Empty and fill pages are listed in the
manifest but not written, and the boot PROMs are decoded into `boot_pel*.bin`.

Standard library only.
"""

import csv
import hashlib
import io
import sys
import time
import urllib.request
import zipfile
from dataclasses import dataclass
from pathlib import Path
from typing import NamedTuple

import segments

RE_ROOT = Path(__file__).resolve().parent
DOWNLOADS = RE_ROOT / "downloads"
FIRMWARE = RE_ROOT / "firmware"
PAGE_SIZE = 0x4000
TIMEOUT = 60
ATTEMPTS = 3
RETRY_SECONDS = 10

PAGE_SIGNATURE = bytes.fromhex("aa550008f9000000")


class Input(NamedTuple):
    name: str
    size: int
    sha256: str
    what: str


INPUTS = (
    Input(
        "OPSYS_2.17_ROM1.U53",
        65536,
        "ae29a4a17b5923b91970ab9da912bb83788dab67d45e5cb284c426ec971a35bd",
        "6809 operating system 2.17, ROM1",
    ),
    Input(
        "H3500_1.0_ROM2.U252",
        262144,
        "3926e9c527c4006ce0ff432c5679aae7f331f9106c0be006cea06b37b3708d51",
        "effect ROM2, 1.0",
    ),
    Input(
        "215031-A_5D00_ROM3-22.U253",
        262144,
        "062f1db260e583818350a9da0bc6a1a6e5704b6239ab1a214c199e0f87373c3b",
        "effect ROM3, checksum 0x5D00",
    ),
    Input(
        "215033-A_A500_ROM4.U251",
        131072,
        "65092903704cf615c0801f2da7a208bf8c17a0f3863015179f4d80d9e7d56821",
        "effect ROM4, checksum 0xA500",
    ),
    Input(
        "PROMSL1A.U113",
        32,
        "5833a32861cb7c29e9f346abf4bfad14904aae55200d1aa542855c67db4de000",
        "DSP 1 boot PROM A",
    ),
    Input(
        "PROMSL2A.U123",
        32,
        "849f46810f2ff24df2ad6c2ab684515fbc37f2968872acb9eec1748c14e20a59",
        "DSP 2 boot PROM A",
    ),
    Input(
        "PROMSL3A.U133",
        32,
        "ae29407f26ae0398e4fd5031b5e79a7e4e020b7d59d4c39ac6a17af8bd7d624e",
        "DSP 3 boot PROM A",
    ),
    Input(
        "PROMSL1B.U114",
        32,
        "8147f16c2e1eb6bdbca05d57f1c0f7dce5b6adc1a21820be6bb1b70bb490116b",
        "DSP 1 boot PROM B",
    ),
    Input(
        "PROMSL2B.U124",
        32,
        "8147f16c2e1eb6bdbca05d57f1c0f7dce5b6adc1a21820be6bb1b70bb490116b",
        "DSP 2 boot PROM B",
    ),
    Input(
        "PROMSL3B.U134",
        32,
        "8147f16c2e1eb6bdbca05d57f1c0f7dce5b6adc1a21820be6bb1b70bb490116b",
        "DSP 3 boot PROM B",
    ),
    Input(
        "PALS1-4.U56.jed",
        2909,
        "ba388192213569df8992cc1180c3be9f39b5775b88b39943083d912654a4e6f3",
        "PAL16L8B, U56",
    ),
    Input(
        "PALS2-6.U103.jed",
        2909,
        "56b616ea53acfbd79fe5305401fe403cc40c3ff217472044d96549e06651aa03",
        "PAL16L8B, U103",
    ),
)


class Source(NamedTuple):
    name: str
    size: int
    sha256: str
    what: str
    origin: str
    captures: tuple[str, ...]

    @property
    def urls(self) -> tuple[str, ...]:
        # `id_` asks the Wayback Machine for the bytes as they were served,
        # without its page rewriting.
        archived = tuple(
            f"https://web.archive.org/web/{capture}id_/{self.origin}"
            for capture in self.captures
        )
        return (*archived, self.origin)


FIRMWARE_ZIP = Source(
    "H3500_DFX.zip",
    204715,
    "b2f0c220ed88067de0ca6f41de4d8e5e6927bd47b1e3fc475437ccc1435f1250",
    "Eventide's H3500 firmware set: the four ROMs, six DSP boot PROMs and two PAL16L8 maps",
    "https://dbwbp.com/synthbin/H3500_DFX.zip",
    ("20261019225634", "20240701125225"),
)
MANUAL = Source(
    "h3500.pdf",
    46595033,
    "6d377f957e739479a5466ced6fa42e42318526cd44c74999ed9ebc2913c16865",
    "H3500 user's manual, 185 scanned pages",
    "https://archive.org/download/h3500/h3500.pdf",
    (),
)
SERVICE = Source(
    "H3000-Service.pdf",
    7209891,
    "9d4de4f75db72f75338f25d9fbbf4e2fcdf2c1c15c17e97a613a519a1eba5ee2",
    "Eventide H3000 service manual, October 1989, 62 scanned pages",
    "https://cdn.eventideaudio.com/uploads/2021/09/H3000-Service.pdf",
    (),
)


@dataclass
class Record:
    filename: str
    source: str
    source_offset: int | None
    size: int
    processor: str
    cpu_address: int | None
    kind: str
    page_type: int | None
    sub_page: int | None
    payload: bytes
    duplicate_of: str = ""
    note: str = ""
    tag: int | None = None
    segment_offset: int | None = None
    length: int | None = None

    @property
    def stem(self) -> str:
        return self.filename.removesuffix(".bin")


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def matches(data: bytes, source: Source) -> bool:
    return len(data) == source.size and sha256(data) == source.sha256


def local_copy(source: Source) -> bytes | None:
    """The source from `downloads/`, under its own name or any other."""
    named = DOWNLOADS / source.name
    candidates = [named] if named.is_file() else []
    if DOWNLOADS.is_dir():
        candidates += sorted(
            path
            for path in DOWNLOADS.iterdir()
            if path != named and path.is_file() and path.stat().st_size == source.size
        )
    for path in candidates:
        data = path.read_bytes()
        if matches(data, source):
            return data
    return None


def download(source: Source) -> bytes | None:
    request_headers = {"User-Agent": "h35k-prepare-firmware/1"}
    for url in source.urls:
        for attempt in range(1, ATTEMPTS + 1):
            try:
                request = urllib.request.Request(url, headers=request_headers)
                with urllib.request.urlopen(request, timeout=TIMEOUT) as response:
                    data = response.read()
            except OSError as error:
                if attempt < ATTEMPTS:
                    time.sleep(RETRY_SECONDS)
                    continue
                print(f"  {url}: {error}")
                break
            if matches(data, source):
                return data
            print(f"  {url}: {len(data)} bytes that are not {source.name}")
            break
    return None


def fetch(source: Source) -> bool:
    if local_copy(source) is not None:
        print(f"{source.name}: present")
        return True
    print(f"{source.name}: downloading")
    data = download(source)
    if data is None:
        return False
    DOWNLOADS.mkdir(parents=True, exist_ok=True)
    partial = DOWNLOADS / f"{source.name}.part"
    partial.write_bytes(data)
    partial.replace(DOWNLOADS / source.name)
    print(f"{source.name}: downloaded")
    return True


def ask_for(source: Source) -> None:
    print(f"\n{source.name}: could not be downloaded")
    print(f"  {source.what}")
    print(f"  {source.size} bytes, sha256 {source.sha256}")
    print(f"  address: {source.origin}")
    print(
        f"Find it elsewhere, in an archive or a mirror, and put it into\n  {DOWNLOADS}/\n"
        "under any name: a file counts when its SHA-256 matches.\n"
    )


def ensure(source: Source) -> None:
    """Present in `downloads/`, downloaded, or asked for interactively."""
    if fetch(source):
        return
    DOWNLOADS.mkdir(parents=True, exist_ok=True)
    ask_for(source)
    if not sys.stdin.isatty():
        raise SystemExit("then run the make target again")
    while local_copy(source) is None:
        try:
            input("Press Enter once it is there, or Ctrl-C to stop. ")
        except (EOFError, KeyboardInterrupt):
            raise SystemExit("\nstopped") from None
    print(f"{source.name}: present")


def extract_firmware(archive: bytes) -> None:
    """Verify the zip's chip members and write them into `firmware/`."""
    failures = []
    chips = {}
    with zipfile.ZipFile(io.BytesIO(archive)) as zipped:
        members = set(zipped.namelist())
        for chip in INPUTS:
            if chip.name not in members:
                failures.append(f"{chip.name}: missing from {FIRMWARE_ZIP.name}")
                continue
            data = zipped.read(chip.name)
            if len(data) != chip.size:
                failures.append(f"{chip.name}: {len(data)} bytes, expected {chip.size}")
            if sha256(data) != chip.sha256:
                failures.append(
                    f"{chip.name}: sha256 {sha256(data)}, expected {chip.sha256}"
                )
            chips[chip.name] = data
    if failures:
        print("input verification failed:")
        for failure in failures:
            print(f"  {failure}")
        raise SystemExit(1)
    FIRMWARE.mkdir(parents=True, exist_ok=True)
    for name, data in chips.items():
        (FIRMWARE / name).write_bytes(data)
    print(f"firmware: {len(chips)} chips verified and extracted to {FIRMWARE}")


def byte_sum(data: bytes) -> int:
    return sum(data) & 0xFFFF


def page_note(page: bytes) -> str:
    if all(byte == 0xFF for byte in page):
        return "not written: all 0xFF"
    changed = [index for index, byte in enumerate(page) if byte != 0xFF]
    if len(changed) == 1:
        index = changed[0]
        return (
            f"not written: 0x{index:04x} bytes are 0xFF, "
            f"last byte 0x{page[index]:02x} is the checksum-adjust byte"
        )
    return f"not written: no AA55 signature, {len(changed)} non-0xFF bytes"


def classify_page(page: bytes) -> tuple[str, int | None, int | None, str]:
    if page[:8] != PAGE_SIGNATURE:
        return (
            ("empty", None, None, page_note(page))
            if all(byte == 0xFF for byte in page)
            else ("fill", None, None, page_note(page))
        )
    page_type = page[8]
    sub_page = page[9]
    if 0x65 <= page_type <= 0x7B:
        return "code", page_type, sub_page, ""
    if 0xC8 <= page_type <= 0xCB:
        return "presets", page_type, sub_page, ""
    return "unknown", page_type, sub_page, f"unexpected page type 0x{page_type:02x}"


rom_source = {
    "rom1": "OPSYS_2.17_ROM1.U53",
    "rom2": "H3500_1.0_ROM2.U252",
    "rom3": "215031-A_5D00_ROM3-22.U253",
    "rom4": "215033-A_A500_ROM4.U251",
}


def rom_pages(rom: str, data: bytes) -> list[Record]:
    records = []
    for offset in range(0, len(data), PAGE_SIZE):
        page = data[offset : offset + PAGE_SIZE]
        kind, page_type, sub_page, note = classify_page(page)
        tag = (
            f"_t{page_type:02x}_s{sub_page:02x}"
            if page_type is not None and sub_page is not None
            else f"_{kind}"
        )
        blank = kind in ("empty", "fill")
        records.append(
            Record(
                filename=f"{rom}_{offset:05x}{tag}.bin",
                source=rom_source[rom],
                source_offset=offset,
                size=len(page),
                processor="none" if blank else "6809",
                cpu_address=None if blank else 0x0000,
                kind=kind,
                page_type=page_type,
                sub_page=sub_page,
                payload=page,
                note=note,
            )
        )
    return records


# ROM2 0x20000..0x2FFFF repeats ROM4 0x00000..0x0FFFF; only the 0x69 page differs.
DUPLICATES = {
    0x20000: ("rom4_00000_t6b_s00", ()),
    0x24000: ("rom4_04000_t69_s02", (0x2422A, 0x24230)),
    0x28000: ("rom4_08000_t65_s02", ()),
    0x2C000: ("rom4_0c000_t6c_s00", ()),
}


def rom_of(source: str) -> str:
    name = Path(source).name
    for rom, filename in rom_source.items():
        if name == filename:
            return rom
    raise SystemExit(f"no ROM label for {source}")


def record_label(record: Record) -> str:
    if record.kind == "dsp-program":
        return record.stem
    return f"{record.filename}@0x{record.source_offset:05x}"


def segment_records(page: Record) -> list[Record]:
    data = (FIRMWARE / page.source).read_bytes()
    offset = page.source_offset or 0
    page_data = data[offset : offset + PAGE_SIZE]
    rom = rom_of(page.source)
    records = []
    for segment in segments.parse_page(page_data, page.filename):
        kind = segments.kind(segment.tag, segment.payload)
        absolute = offset + segment.offset
        if kind == "dsp-program":
            start = int.from_bytes(segment.payload[:2], "big")
            payload = segment.payload[2:]
            filename = f"dsp_{segment.tag:04x}_{rom}_{absolute:05x}.bin"
            processor = "tms32010"
            cpu_address = start
            size = len(payload)
            note = f"segment of {page.filename}; start word 0x{start:04x}"
        else:
            filename = page.filename
            payload = segment.raw
            processor = "6809" if kind == "code" else "none"
            cpu_address = (
                segment.offset + segments.HEADER_SIZE if kind == "code" else None
            )
            size = segment.length
            note = f"segment of {page.filename}"
        records.append(
            Record(
                filename=filename,
                source=page.source,
                source_offset=absolute,
                size=size,
                processor=processor,
                cpu_address=cpu_address,
                kind=kind,
                page_type=None,
                sub_page=None,
                payload=payload,
                note=note,
                tag=segment.tag,
                segment_offset=segment.offset,
                length=segment.length,
            )
        )
    return records


A_BITS = (11, 12, 0, 9, 13, 10, 1, 8)
B_BITS = (6, 14, 2, 15, 3, 7, 4, 5)
PERM = (2, 1, 3, 0, 4)


def decode_boot_prom(a: bytes, b: bytes) -> bytes:
    words = bytearray()
    for word in range(32):
        chip = sum(((word >> PERM[index]) & 1) << index for index in range(5))
        value = 0
        for bit, data_bit in enumerate(A_BITS):
            value |= ((a[chip] >> bit) & 1) << data_bit
        for bit, data_bit in enumerate(B_BITS):
            value |= ((b[chip] >> bit) & 1) << data_bit
        words.extend(value.to_bytes(2, "big"))
    return bytes(words)


def boot_prom_records() -> list[Record]:
    records = []
    for number, (a_name, b_name) in enumerate(
        (
            ("PROMSL1A.U113", "PROMSL1B.U114"),
            ("PROMSL2A.U123", "PROMSL2B.U124"),
            ("PROMSL3A.U133", "PROMSL3B.U134"),
        ),
        start=1,
    ):
        a = (FIRMWARE / a_name).read_bytes()
        b = (FIRMWARE / b_name).read_bytes()
        payload = decode_boot_prom(a, b)
        words = [
            int.from_bytes(payload[index : index + 2], "big")
            for index in range(0, 64, 2)
        ]
        if words[:2] != [0xF900, 0x0004]:
            raise SystemExit(f"boot PROM {number}: words 0..1 are not F900 0004")
        if words[0x16:0x18] != [0xF900, 0x0800]:
            raise SystemExit(f"boot PROM {number}: words 0x16..0x17 are not F900 0800")
        if words[4] != 0x7E00 + number:
            raise SystemExit(f"boot PROM {number}: word 4 is not 0x7E0{number}")
        records.append(
            Record(
                f"boot_pel{number}.bin",
                f"{a_name};{b_name}",
                None,
                64,
                "tms32010",
                0x0000,
                "boot-prom",
                None,
                None,
                payload,
                note="decoded boot PROM; A/B wiring perm [2,1,3,0,4]",
            )
        )
    return records


def mark_segment_duplicates(records: list[Record]) -> None:
    segment_rows = [
        record
        for record in records
        if record.tag is not None
        and record.kind in ("dsp-program", "code", "descriptor")
    ]
    groups: dict[tuple[int, str], list[Record]] = {}
    for record in segment_rows:
        groups.setdefault((record.tag, sha256(record.payload)), []).append(record)
    for tag, group in groups.items():
        if len(group) < 2:
            continue
        ordered = sorted(
            group,
            key=lambda record: (
                rom_of(record.source) == "rom2"
                and 0x20000
                <= (record.source_offset or 0) - (record.segment_offset or 0)
                < 0x30000
            ),
        )
        canonical = ordered[0]
        for record in ordered[1:]:
            record.duplicate_of = record_label(canonical)
    by_tag: dict[int, list[Record]] = {}
    for record in segment_rows:
        by_tag.setdefault(record.tag, []).append(record)
    for tag, group in by_tag.items():
        first = group[0]
        for record in group[1:]:
            if record.payload != first.payload:
                addition = (
                    f"same tag 0x{tag:04x} as {record_label(first)} "
                    "with different content"
                )
                record.note = f"{record.note}; {addition}" if record.note else addition


def split_roms() -> list[Record]:
    rom1 = (FIRMWARE / "OPSYS_2.17_ROM1.U53").read_bytes()
    rom2 = (FIRMWARE / "H3500_1.0_ROM2.U252").read_bytes()
    rom3 = (FIRMWARE / "215031-A_5D00_ROM3-22.U253").read_bytes()
    rom4 = (FIRMWARE / "215033-A_A500_ROM4.U251").read_bytes()

    page_records = [
        Record(
            "rom1_00000_os.bin",
            "OPSYS_2.17_ROM1.U53",
            0x0000,
            0x8000,
            "6809",
            0x8000,
            "os",
            0xFE,
            0x1E,
            rom1[:0x8000],
            note="fixed view 0x0000..0x7FFF at CPU $8000..$FFFF",
        ),
        Record(
            "rom1_08000_tf8_s03.bin",
            "OPSYS_2.17_ROM1.U53",
            0x8000,
            PAGE_SIZE,
            "6809",
            0x0000,
            "code",
            0xF8,
            0x03,
            rom1[0x8000:0xC000],
            note="banked OS page; 0xA000..0xBFFF is 0xFF fill",
        ),
        Record(
            "rom1_0c000_fill.bin",
            "OPSYS_2.17_ROM1.U53",
            0xC000,
            PAGE_SIZE,
            "none",
            None,
            "fill",
            None,
            None,
            rom1[0xC000:0x10000],
            note=page_note(rom1[0xC000:0x10000]),
        ),
    ]
    page_records += rom_pages("rom2", rom2)
    page_records += rom_pages("rom3", rom3)
    page_records += rom_pages("rom4", rom4)

    by_stem = {record.stem: record for record in page_records}
    for offset, (other_name, differences) in DUPLICATES.items():
        record = next(
            record
            for record in page_records
            if record.source.endswith("H3500_1.0_ROM2.U252")
            and record.source_offset == offset
        )
        other = by_stem[other_name]
        actual = tuple(
            offset + index
            for index, (left, right) in enumerate(zip(record.payload, other.payload))
            if left != right
        )
        if actual != differences:
            raise SystemExit(
                f"{record.filename}: differs from {other_name} at "
                f"{', '.join(hex(item) for item in actual) or 'no offsets'}, "
                f"expected {', '.join(hex(item) for item in differences) or 'none'}"
            )
        record.duplicate_of = other_name
        if differences:
            record.duplicate_of += (
                f" (differs at {', '.join(hex(item) for item in differences)})"
            )

    records = []
    for page in page_records:
        records.append(page)
        records.extend(segment_records(page))

    boot_check = decode_boot_prom(bytes([0xBB] * 32), bytes([0x22] * 32))
    if boot_check != bytes.fromhex("7f80") * 32:
        raise SystemExit("boot PROM decoder self-check failed: fill pair is not NOP")
    records.extend(boot_prom_records())
    mark_segment_duplicates(records)
    return records


def print_checksums(roms: dict[str, bytes]) -> bool:
    print("byte sums:")
    for rom, data in roms.items():
        print(f"  {rom}: 0x{byte_sum(data):04X}")
    print("page byte sums:")
    for rom, data in roms.items():
        for offset in range(0, len(data), PAGE_SIZE):
            page = data[offset : offset + PAGE_SIZE]
            print(f"  {rom} 0x{offset:05x}: 0x{byte_sum(page):04X}")
    passed = byte_sum(roms["rom3"]) == 0x5D00 and byte_sum(roms["rom4"]) == 0xA500
    print(
        f"chip checksums: ROM3 0x{byte_sum(roms['rom3']):04X} "
        f"({'ok' if byte_sum(roms['rom3']) == 0x5D00 else 'MISMATCH'}), "
        f"ROM4 0x{byte_sum(roms['rom4']):04X} "
        f"({'ok' if byte_sum(roms['rom4']) == 0xA500 else 'MISMATCH'})"
    )
    return passed


def write_checksums(roms: dict[str, bytes]) -> None:
    with (FIRMWARE / "checksums.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("rom", "page_offset", "byte_sum"))
        for rom, data in roms.items():
            for offset in range(0, len(data), PAGE_SIZE):
                page = data[offset : offset + PAGE_SIZE]
                writer.writerow((rom, f"0x{offset:05x}", f"0x{byte_sum(page):04x}"))


def is_written(record: Record) -> bool:
    if record.kind in ("empty", "fill"):
        return False
    return record.tag is None or record.kind == "dsp-program"


def write_records(records: list[Record]) -> None:
    FIRMWARE.mkdir(parents=True, exist_ok=True)
    written = [record for record in records if is_written(record)]
    expected = {record.filename for record in written}
    for path in FIRMWARE.glob("*.bin"):
        if path.name not in expected:
            path.unlink()
    for record in written:
        (FIRMWARE / record.filename).write_bytes(record.payload)

    columns = (
        "filename",
        "source",
        "source_offset",
        "size",
        "processor",
        "cpu_address",
        "bank",
        "kind",
        "page_type",
        "sub_page",
        "sha256",
        "duplicate_of",
        "note",
        "tag",
        "segment_offset",
        "length",
    )
    with (FIRMWARE / "manifest.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(columns)
        for record in records:
            writer.writerow(
                (
                    record.filename,
                    record.source,
                    ""
                    if record.source_offset is None
                    else f"0x{record.source_offset:05x}",
                    record.size,
                    record.processor,
                    (
                        ""
                        if record.cpu_address is None
                        else f"0x{record.cpu_address:04x}"
                    ),
                    "",
                    record.kind,
                    "" if record.page_type is None else f"0x{record.page_type:02x}",
                    "" if record.sub_page is None else f"0x{record.sub_page:02x}",
                    sha256(record.payload),
                    record.duplicate_of,
                    record.note,
                    "" if record.tag is None else f"0x{record.tag:04x}",
                    (
                        ""
                        if record.segment_offset is None
                        else f"0x{record.segment_offset:05x}"
                    ),
                    "" if record.length is None else record.length,
                )
            )


def main() -> int:
    ensure(FIRMWARE_ZIP)
    ensure(MANUAL)
    ensure(SERVICE)
    archive = local_copy(FIRMWARE_ZIP)
    assert archive is not None
    extract_firmware(archive)

    roms = {
        "rom1": (FIRMWARE / "OPSYS_2.17_ROM1.U53").read_bytes(),
        "rom2": (FIRMWARE / "H3500_1.0_ROM2.U252").read_bytes(),
        "rom3": (FIRMWARE / "215031-A_5D00_ROM3-22.U253").read_bytes(),
        "rom4": (FIRMWARE / "215033-A_A500_ROM4.U251").read_bytes(),
    }
    if not print_checksums(roms):
        raise SystemExit("chip checksum mismatch")

    records = split_roms()
    write_records(records)
    write_checksums(roms)
    written = sum(is_written(record) for record in records)
    print(
        f"firmware: {written} files written, "
        f"{len(records)} manifest records (pages, segments, boot programs)"
    )
    print(f"manifest and checksums written to {FIRMWARE}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
