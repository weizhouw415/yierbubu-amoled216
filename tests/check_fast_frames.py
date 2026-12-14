#!/usr/bin/env python3
"""Validate the packed animation and flash boundaries before installation."""
import hashlib
import math
import struct
import sys
import zlib
from pathlib import Path

assets_size = Path(sys.argv[1]).stat().st_size
blob = Path(sys.argv[2]).read_bytes()
magic, width, height, characters, count, frame_bytes, total_bytes = struct.unpack_from("<8s6I", blob)
assert magic == b"YIERFRM2"
assert (width, height, characters, frame_bytes, total_bytes) == (240, 240, 2, 240 * 240 * 2, len(blob))
assert (assets_size + 4095) & ~4095 == 0x944000
assert 0x944000 + len(blob) <= 0xBF0000
header_bytes = 64 + characters * count * 24
assert header_bytes < len(blob)
last_end = header_bytes
unpacked = []
for i in range(characters * count):
    offset, size, x, y, radius_x, radius_y = struct.unpack_from("<II4f", blob, 64 + i * 24)
    assert all(math.isfinite(value) for value in (x, y, radius_x, radius_y))
    if not size:
        assert offset == 0
        continue
    assert offset >= last_end and offset + size <= len(blob)
    image = zlib.decompress(blob[offset:offset + size])
    assert len(image) == frame_bytes
    last_end = offset + size
    unpacked.append((i, image, radius_x, radius_y))
assert last_end == len(blob)
assert len(unpacked) > 300
assert unpacked[0][2] > 1 and unpacked[0][3] > 1
assert unpacked[0][1] != unpacked[1][1]
assert unpacked[0][1] != next(image for i, image, _, _ in unpacked if i == count)
print(f"Validated {len(unpacked)} compressed frames; SHA-256 {hashlib.sha256(blob).hexdigest()}")
