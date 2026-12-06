"""Build a tiny two-triangle installation and exercise the reader and startup host."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
from v4_fixtures import container, split_blocks


def install(native):
    model = native / 'pl/m_equip/pl001_0000/arm/mod/M_arm001_0000.MOD3'
    model.parent.mkdir(parents=True)
    positions = struct.pack('<9f', 0, 0, 1, 1, 0, 1, 0, 1, 1)
    indices = struct.pack('<3H', 0, 1, 2)
    header = bytearray(96)
    header[:6] = b'MOD\x00\xed\x00'
    struct.pack_into('<H', header, 8, 3)
    struct.pack_into('<I', header, 16, 6)
    struct.pack_into('<Q', header, 24, 72)
    struct.pack_into('<3Q', header, 72, 96, 336, 408)
    records = bytearray(240)
    for i, mask in enumerate((1, 2, 1)):
        offset = i * 80
        struct.pack_into('<H', records, offset + 2, 3)
        records[offset + 8] = mask
        records[offset + 14] = 12
        struct.pack_into('<3I', records, offset + 28, 3 if i == 2 else 0, 3, 3 if i == 2 else 0)
    model.write_bytes(header + records + struct.pack('<9f', 0, 0, 0, 1, 0, 0, 0, 1, 0)
                      + positions + indices * 2)
    shape = model.with_suffix('.mhwishape')
    shape.write_bytes(container({1:(f'0 1 2 0 3 0 3 3 3 72 12 12 '
                     f'{hashlib.sha256(positions).hexdigest()} {hashlib.sha256(indices).hexdigest()} 2\n'
                     '"抬起" all 0 0.125 0\nend\n"local patch" indexed\n1 -0.5 0 3\nend\n').encode()}))
    return model, shape


def check_reload(native, model, shape, host, draws):
    for part, outfit in [('body', '001'), ('arm', '002')]:
        directory = native / f'pl/m_equip/pl{outfit}_0000/{part}/mod'
        directory.mkdir(parents=True)
        (directory / f'm_{part}{outfit}_0000.mod3').write_bytes(model.read_bytes())
        (directory / f'm_{part}{outfit}_0000.mhwishape').write_bytes(shape.read_bytes())
    # This sibling has no readable geometry. It must not mask a mismatch on the registered arm.
    model.with_name('unreadable.mod3').write_bytes(b'broken')
    original = shape.read_bytes()
    header = split_blocks(original)[1].decode('utf-8').splitlines()[0].split()
    header[-1] = '3'
    keys = '"local patch" indexed\n1 -0.5 0 3\nend\n"new" all 9 0 0\nend\n"抬起" all 0 4 0\nend\n'
    revised = shape.with_name('reordered.fixture')
    revised.write_bytes(container({1:(' '.join(header) + '\n' + keys).encode()}))
    header[-3] = '0' * 64
    shape.with_name('mismatch.fixture').write_bytes(container({1:(' '.join(header) + '\n' + keys).encode()}))
    try:
        subprocess.run([host, '2', shape], check=True)
        if draws:
            shape.write_bytes(original)
            subprocess.run([draws, '--reload', native, shape], check=True)
    finally:
        shape.write_bytes(original)
    print('PASS V4 reload: reordered names, retained failures and retry, stale wrist group and fresh wear')


def main(out, checker, offsets, host=None, draws=None):
    native = out / 'nativePC'
    model, shape = install(native)
    expected = 'arms pl/m_equip/pl001_0000/arm/mod/m_arm001_0000.mod3 LOD0/1 record 2 vertices 3 "抬起" "local patch"'
    renamed = shape.rename(shape.with_name('renamed.mhwishape'))
    rejected = subprocess.run([checker,native,renamed],capture_output=True)
    assert rejected.returncode == 1 and not rejected.stdout
    renamed.rename(shape)
    actual = subprocess.check_output([checker,native,shape], encoding='utf-8')
    assert actual.strip() == expected, actual
    if host:
        subprocess.run([host,'2'],check=True)
    shape.with_name(shape.stem + '-lod0-1.f32').write_bytes(struct.pack('<18f', *(0, .125, 0) * 3, 0, 0, 0, -.5, 0, 3, 0, 0, 0))
    subprocess.run([offsets, native, shape], check=True)
    payload = shape.read_bytes()
    shape.write_bytes(container({1:split_blocks(payload)[1].replace('抬起'.encode(), b'\xff')}))
    rejected = subprocess.run([checker, native, shape], capture_output=True)
    assert rejected.returncode == 1 and b'UTF-8' in rejected.stderr, rejected
    shape.write_bytes(payload)
    original = model.read_bytes()
    data = bytearray(original)
    struct.pack_into('<f', data, 372, 0.25)
    model.write_bytes(data)
    rejected = subprocess.run([checker, native, shape], capture_output=True)
    assert rejected.returncode == 1 and b'base_mismatch' in rejected.stderr, rejected
    if host:
        subprocess.run([host, '0'], check=True)
    model.write_bytes(original)
    reference = shape.with_name(shape.stem + '-lod0-1.f32')
    saved_reference = reference.rename(out / reference.name)
    saved = shape.rename(out / shape.name)
    if host:
        subprocess.run([host, '0'], check=True)
    saved.rename(shape)
    saved_reference.rename(reference)
    if host:
        check_reload(native, model, shape, host, draws)
    print(f'PASS replacement V4: {expected}\nFixture: {model.parent}')


if __name__ == '__main__':
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
