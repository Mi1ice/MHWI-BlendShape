"""V4 envelopes for isolated offline fixtures. Golden offsets come from the input assets."""
from pathlib import Path

MAGIC = b'MHWI_EQUIPMENT_V4 ' + b'0' * 32


def container(blocks):
    ordered = sorted(blocks.items())
    directory = b''.join(f'{n} {len(data)}\n'.encode() for n, data in ordered)
    return MAGIC + f' {len(ordered)}\n'.encode() + directory + b''.join(data for _, data in ordered)


def split_blocks(raw):
    header, raw = raw.split(b'\n', 1)
    count = int(header.split()[2])
    rows = []
    for _ in range(count):
        line, raw = raw.split(b'\n', 1)
        rows.append(tuple(map(int, line.split())))
    result = {}
    for n, length in rows:
        result[n], raw = raw[:length], raw[length:]
    assert not raw
    return result


def stage_legacy(source, dest):
    magic, data = source.read_bytes().split(b' ', 1)
    assert magic == b'MHWI_EQUIPMENT_V3'
    ordinal = int(data.split(None, 2)[1])
    blocks = split_blocks(dest.read_bytes()) if dest.exists() else {}
    assert ordinal not in blocks
    blocks[ordinal] = data
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_bytes(container(blocks))
    return ordinal
