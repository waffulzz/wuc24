#!/usr/bin/env python3
"""Build Check Mii Out banner data from a saved WiiConnect24 contest message."""

import argparse
import re
import struct
import zlib
from email import policy
from email.parser import BytesParser
from pathlib import Path


STORAGE_SIZE = 0x8000
DETAIL_OFFSET = 0x20
IMAGE_OFFSET = 0x220
DETAIL_SIZE = 0xA8
IMAGE_SIZE = 0x4800


def build_storage(raw_message: bytes) -> bytes:
    message = BytesParser(policy=policy.default).parsebytes(raw_message)
    if (message.get("X-Wii-Cmd") != "00080001" or
            message.get("X-Wii-AppId") != "3-48415041-3031"):
        raise ValueError("expected a Check Mii Out contest message")

    details = []
    thumbnails = []
    for part in message.iter_parts():
        name = part.get_filename() or ""
        if re.fullmatch(r"con_detail[0-9]+\.bin", name):
            details.append(part.get_payload(decode=True))
        elif re.fullmatch(r"thumbnail_[0-9]+\.tpl", name):
            thumbnails.append(part.get_payload(decode=True))

    if len(details) != 1 or len(thumbnails) > 1:
        raise ValueError("expected one contest detail and at most one thumbnail")
    detail = details[0]
    if (detail is None or len(detail) != DETAIL_SIZE or
            not detail.startswith(b"CD\0\0") or detail[0x20:0x24] != b"CD\0\x88"):
        raise ValueError("invalid contest detail")
    thumbnail = thumbnails[0] if thumbnails else b""
    expected_size = IMAGE_SIZE if detail[0x2D] & 0x02 else 0
    if thumbnail is None or len(thumbnail) != expected_size:
        raise ValueError("the thumbnail does not match the contest detail's image flag")

    storage = bytearray(STORAGE_SIZE)
    struct.pack_into(">5I", storage, 0, 1, len(detail), zlib.crc32(detail),
                     len(thumbnail), zlib.crc32(thumbnail))
    storage[DETAIL_OFFSET:DETAIL_OFFSET + len(detail)] = detail
    storage[IMAGE_OFFSET:IMAGE_OFFSET + len(thumbnail)] = thumbnail
    return bytes(storage)


def replace_storage(container: bytes, original: bytes, replacement: bytes) -> bytes:
    if not container.startswith(b"VFF ") or len(original) != STORAGE_SIZE:
        raise ValueError("expected a VFF and its extracted 0x8000-byte storage.bin")
    if len(replacement) != STORAGE_SIZE:
        raise ValueError("replacement storage.bin must be 0x8000 bytes")
    if container.count(original) != 1:
        raise ValueError("the extracted storage.bin must occupy one contiguous region in the VFF")
    offset = container.index(original)
    return container[:offset] + replacement + container[offset + STORAGE_SIZE:]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("message", type=Path, help="contest .msg from the WiiConnect24 inbox")
    parser.add_argument("output", type=Path, help="path for the generated storage.bin or VFF")
    parser.add_argument("--replace-vff", nargs=2, type=Path,
                        metavar=("ORIGINAL_VFF", "EXTRACTED_STORAGE"),
                        help="copy the VFF with its original storage.bin replaced")
    args = parser.parse_args()
    try:
        storage = build_storage(args.message.read_bytes())
        if args.replace_vff:
            container, original = args.replace_vff
            storage = replace_storage(container.read_bytes(), original.read_bytes(), storage)
        with args.output.open("xb") as output:
            output.write(storage)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
