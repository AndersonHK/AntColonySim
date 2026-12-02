#!/usr/bin/env python3
"""Copy the approved Windows icon and extract its largest PNG frame."""

import argparse
import struct
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "branding" / "engine.ico"
SIZES = (16, 24, 32, 48, 64, 128, 256)
ICO_HEADER = struct.Struct("<HHH")
ICO_ENTRY = struct.Struct("<BBBBHHII")
PNG_HEADER = struct.Struct(">8sI4sIIBBBBB")
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PNG_END = b"\x00\x00\x00\x00IEND\xaeB\x60\x82"


def read_images(data):
    directory_end = ICO_HEADER.size + ICO_ENTRY.size * len(SIZES)
    if len(data) < directory_end or ICO_HEADER.unpack_from(data) != (0, 1, len(SIZES)):
        raise ValueError("Expected an ICO with seven icon frames")

    images = []
    next_offset = directory_end
    for index, size in enumerate(SIZES):
        entry = ICO_HEADER.size + ICO_ENTRY.size * index
        width, height, colors, reserved, planes, depth, length, offset = ICO_ENTRY.unpack_from(
            data, entry)
        if ((width, height, colors, reserved) != (size % 256, size % 256, 0, 0)
                or planes not in (0, 1) or depth != 32):
            raise ValueError(f"Invalid {size}-pixel icon directory entry")
        end = offset + length
        if offset != next_offset or end > len(data) or length < PNG_HEADER.size + len(PNG_END):
            raise ValueError(f"Invalid {size}-pixel icon frame bounds")

        image = data[offset:end]
        expected_header = (PNG_SIGNATURE, 13, b"IHDR", size, size, 8, 6, 0, 0, 0)
        if PNG_HEADER.unpack_from(image) != expected_header or not image.endswith(PNG_END):
            raise ValueError(f"Expected an {size}-pixel RGBA PNG icon frame")
        images.append((size, image))
        next_offset = end

    if next_offset != len(data):
        raise ValueError("Unexpected data after the last icon frame")
    return images


def build_images(source):
    return read_images(source.read_bytes())


def icon_bytes():
    """Return the validated, byte-for-byte public ICO."""
    data = SOURCE.read_bytes()
    read_images(data)
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    data = SOURCE.read_bytes()
    images = read_images(data)
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / "antcolonysim.ico").write_bytes(data)
    (args.output / "antcolonysim.png").write_bytes(images[-1][1])


if __name__ == "__main__":
    main()
