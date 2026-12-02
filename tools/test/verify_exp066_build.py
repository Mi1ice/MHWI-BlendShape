"""Verify a clean Release rebuild against the accepted image, allowing only PE timestamps."""
import argparse
import hashlib
import struct
from pathlib import Path

ACCEPTED = "f5250923f4acc333ad8e6b1eecc37c033df603f6d6537836ebb7caf67f44bfb7"

def timestamp_fields(image):
    header = struct.unpack_from("<I", image, 60)[0]
    optional = header + 24
    assert image[header:header+4] == b"PE\0\0"
    assert struct.unpack_from("<H", image, optional)[0] == 0x20b
    rva, size = struct.unpack_from("<II", image, optional + 112 + 6 * 8)
    assert size and size % 28 == 0
    table = optional + struct.unpack_from("<H", image, header + 20)[0]
    for index in range(struct.unpack_from("<H", image, header + 6)[0]):
        address, section_size, raw = struct.unpack_from("<III", image, table + index * 40 + 12)
        if address <= rva and rva + size <= address + section_size:
            return (header + 8, *(raw + rva - address + i + 4 for i in range(0, size, 28)))
    raise ValueError("missing debug directory")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("rebuild", type=Path)
    args = parser.parse_args()
    archive = args.archive.read_bytes()
    rebuilt = bytearray(args.rebuild.read_bytes())
    assert hashlib.sha256(archive).hexdigest() == ACCEPTED
    assert timestamp_fields(archive) == timestamp_fields(rebuilt)
    print("raw rebuild", hashlib.sha256(rebuilt).hexdigest())
    for offset in timestamp_fields(archive):
        rebuilt[offset:offset+4] = archive[offset:offset+4]
    assert rebuilt == archive
    print("all bytes match at the two accepted PE timestamps", ACCEPTED)
