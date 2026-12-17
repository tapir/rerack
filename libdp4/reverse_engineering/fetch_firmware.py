#!/usr/bin/env python3
"""Fetch and verify the DP/4 ROM archive and reference PDFs, then stage the ROMs.

Downloads are cached in `downloads/` under canonical names. The verified ROMs
and their manifest are written to `firmware/` for the workspace and harness.

Standard library only.
"""

import csv
import hashlib
import io
import sys
import time
import urllib.request
import zipfile
from pathlib import Path
from typing import NamedTuple

RE_ROOT = Path(__file__).resolve().parent
ROOT = RE_ROOT.parent
DOWNLOADS = RE_ROOT / "downloads"
FIRMWARE = RE_ROOT / "firmware"
TIMEOUT = 60
ATTEMPTS = 3
RETRY_SECONDS = 5


class Source(NamedTuple):
    name: str
    size: int
    sha256: str
    origin: str
    capture: str = ""

    @property
    def urls(self) -> tuple[str, ...]:
        if self.capture:
            # Raw replay avoids the Wayback Machine's content rewriting.
            return (
                f"https://web.archive.org/web/{self.capture}id_/{self.origin}",
                self.origin,
            )
        return (self.origin,)


ARCHIVE = Source(
    name="dp4_v115.zip",
    size=80275,
    sha256="c5b41b43ca0b77615b48f8108ffd699ac557b5c23865d9aa96a0bc2ac6da5f94",
    origin="https://dbwbp.com/synthbin/Ensoniq%20DP4%20EPROM%20Firmware%20%28v1.15%29.zip",
    capture="20240922074854",
)
MANUAL = Source(
    name="dp4_manual.pdf",
    size=38137465,
    sha256="667e3520412d9fca0f6e93396f1b286e8f9fbdfeaa60687d4ac9b20913c31240",
    origin="https://umlsrt.com/StudioDocuments/Ensoniq%20DP4%20Manual%20.pdf",
    capture="20240710085405",
)
DATASHEET = Source(
    name="es5510.pdf",
    size=2629007,
    sha256="0d3a8628a7604c65aa9cc1d6feb0b1f629cb3d0c980cc47f778aa79ec79080b7",
    origin="https://ccrma.stanford.edu/~dattorro/es5510searchable.pdf",
)
SCHEMATICS = Source(
    name="dp4_schematics.pdf",
    size=9194920,
    sha256="a21e112216dad73204ecc239f2793efb3a780a07039bca629f8549efdbb0d9ae",
    origin=(
        "https://audiopro.r-massive.com/Ensoniq/Schematics/"
        "Ensoniq%20DP4%20Schematics.pdf"
    ),
)
SOURCES = (ARCHIVE, MANUAL, DATASHEET, SCHEMATICS)


class Image(NamedTuple):
    member: str
    filename: str
    processor: str
    address: str
    size: int
    sha256: str


IMAGES = (
    Image(
        "DP4_V115_os.bin",
        "os_8000.bin",
        "hd6303",
        "0x8000",
        32768,
        "664c7c0f89ca9a4055bc5d19b84e5f561065dd44ee8dd3282f87ac2e1d7c2465",
    ),
    Image(
        "DP4_V115_ucode.bin",
        "ucode.bin",
        "es5510",
        "0x0",
        131072,
        "392f689ef2b9b2fcdfe0ce021fc8b5ea04d609fe5ce1d4928f47a321d7311302",
    ),
)


def matches(data: bytes, size: int, sha256: str) -> bool:
    return len(data) == size and hashlib.sha256(data).hexdigest() == sha256


def local_copy(source: Source, path: Path) -> bytes | None:
    if not path.is_file() or path.stat().st_size != source.size:
        return None
    data = path.read_bytes()
    return data if matches(data, source.size, source.sha256) else None


def download(source: Source) -> bytes | None:
    for url in source.urls:
        print(f"{source.name}: downloading from {url}", flush=True)
        request = urllib.request.Request(
            url, headers={"User-Agent": "dp4-fetch-firmware/1"}
        )
        for attempt in range(1, ATTEMPTS + 1):
            try:
                with urllib.request.urlopen(request, timeout=TIMEOUT) as response:
                    data = response.read(source.size + 1)
            except OSError as error:
                print(f"  {url}: {error}", flush=True)
                if attempt < ATTEMPTS:
                    time.sleep(RETRY_SECONDS)
                continue
            if matches(data, source.size, source.sha256):
                return data
            print(f"  {url}: size or SHA-256 does not match {source.name}")
            break
    return None


def fetch(source: Source) -> bytes | None:
    target = DOWNLOADS / source.name
    data = local_copy(source, target)
    if data is not None:
        print(f"{source.name}: verified cached copy")
        return data
    for path in sorted(DOWNLOADS.iterdir()):
        if path != target and (data := local_copy(source, path)) is not None:
            print(f"{source.name}: verified local copy {path.name}")
            break
    else:
        data = download(source)
    if data is None:
        print(f"{source.name}: place a matching file in {DOWNLOADS} and rerun")
        print(f"  {source.size} bytes, SHA-256 {source.sha256}")
        return None
    partial = target.with_suffix(target.suffix + ".part")
    partial.write_bytes(data)
    partial.replace(target)
    return data


def stage(blob: bytes) -> None:
    roms = []
    with zipfile.ZipFile(io.BytesIO(blob)) as archive:
        for image in IMAGES:
            data = archive.read(image.member)
            if not matches(data, image.size, image.sha256):
                raise SystemExit(f"{ARCHIVE.name}: {image.member} does not match")
            roms.append((image, data))

    FIRMWARE.mkdir(parents=True, exist_ok=True)
    source = (DOWNLOADS / ARCHIVE.name).relative_to(ROOT).as_posix()
    with (FIRMWARE / "manifest.csv").open("w", newline="") as manifest:
        writer = csv.writer(manifest, lineterminator="\n")
        writer.writerow(
            ("filename", "source", "processor", "address", "size", "sha256")
        )
        for image, data in roms:
            (FIRMWARE / image.filename).write_bytes(data)
            writer.writerow(
                (
                    image.filename,
                    f"{source}:{image.member}",
                    image.processor,
                    image.address,
                    image.size,
                    image.sha256,
                )
            )
    print(f"firmware: {len(IMAGES)} images and manifest.csv written to {FIRMWARE}")


def main() -> int:
    DOWNLOADS.mkdir(parents=True, exist_ok=True)
    files = {source: fetch(source) for source in SOURCES}
    blob = files[ARCHIVE]
    if blob is None or any(data is None for data in files.values()):
        raise SystemExit("required downloads are missing")
    stage(blob)
    return 0


if __name__ == "__main__":
    sys.exit(main())
