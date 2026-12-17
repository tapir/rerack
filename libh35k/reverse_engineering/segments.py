#!/usr/bin/env python3
"""Parse and classify H3500 16 KiB page segment chains.

A page starts with an 0xAA55 header segment and ends with an 0xFFFF end segment.
Each segment is an 8-byte header {tag: u16 BE, length: u16 BE including the
header, four more bytes} followed by its payload. A chain never crosses a page
boundary.
"""

from typing import NamedTuple

PAGE_SIZE = 0x4000
PAGE_TAG = 0xAA55
END_TAG = 0xFFFF
HEADER_SIZE = 8


class Segment(NamedTuple):
    offset: int
    tag: int
    length: int
    raw: bytes
    payload: bytes

    @property
    def end(self) -> int:
        return self.offset + self.length


def parse_page(page: bytes, where: str) -> list[Segment]:
    """The segments of one 16 KiB page, or [] when the page has no AA55 chain."""
    if len(page) != PAGE_SIZE:
        raise ValueError(f"{where}: page is {len(page)} bytes, not {PAGE_SIZE}")
    if page[:2] != PAGE_TAG.to_bytes(2, "big"):
        return []
    segments = []
    position = 0
    while True:
        if position + HEADER_SIZE > len(page):
            raise ValueError(f"{where}: truncated segment header at 0x{position:04x}")
        tag = int.from_bytes(page[position : position + 2], "big")
        length = int.from_bytes(page[position + 2 : position + 4], "big")
        if length < HEADER_SIZE:
            raise ValueError(
                f"{where}: segment tag 0x{tag:04x} at 0x{position:04x} has length {length}"
            )
        if position + length > len(page):
            raise ValueError(
                f"{where}: segment tag 0x{tag:04x} at 0x{position:04x} crosses the page"
            )
        raw = page[position : position + length]
        segments.append(Segment(position, tag, length, raw, raw[HEADER_SIZE:]))
        position += length
        if tag == END_TAG:
            if segments[0].tag != PAGE_TAG:
                raise ValueError(f"{where}: chain does not start with 0xAA55")
            return segments
        if position == len(page):
            raise ValueError(f"{where}: chain has no 0xFFFF end segment")


def is_dsp_program(segment: Segment) -> bool:
    low = segment.tag & 0xFF
    return (
        0x10 <= low <= 0x1F
        and len(segment.payload) >= 2
        and segment.payload[:2] == b"\x08\x00"
    )


def kind(tag: int, payload: bytes) -> str:
    if tag == PAGE_TAG:
        return "header"
    if tag == END_TAG:
        return "end"
    segment = Segment(0, tag, HEADER_SIZE + len(payload), b"", payload)
    if is_dsp_program(segment):
        return "dsp-program"
    high, low = tag >> 8, tag & 0xFF
    if 0x64 <= high <= 0x7B:
        if low == 0:
            return "descriptor"
        if low < 0x10:
            return "code"
    if 0xC8 <= high <= 0xCB:
        return "program-record"
    if 0x96 <= high <= 0xC7:
        return "record"
    if tag == 0xF803:
        return "descriptor"
    if tag in (0xF804, 0xF805):
        return "code"
    return "unknown"
