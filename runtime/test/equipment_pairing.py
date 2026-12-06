"""Run the same installed V3 scenarios through the checker and the public equipment API."""
from pathlib import Path
import os
import shutil
import struct
import subprocess
import sys
from v4_fixtures import container, split_blocks


def stock_shape(index, model):
    lines = iter(index.read_text(encoding='ascii').splitlines())
    for header in lines:
        path, _, count = header.split()
        records = [next(lines).split() for _ in range(int(count))]
        if path == model:
            lod, record, stride, vertices, indices, first, base, stream, before, _, vb, ib, pos, topo = records[0]
            return (f'0 {lod} {record} {stream} {before} {base} {first} '
                    f'{vertices} {indices} {vb} {ib} {stride} {pos} {topo} 1\n"lift" all 0 1 0\nend\n')
    raise AssertionError(model)


def resource(sex, part):
    return f'pl/{sex}_equip/pl001_0000/{part}/mod/{sex}_{part}001_0000.mod3'


def main(out, checker, index, host, chunk):
    native = out / 'nativePC'
    out.mkdir(parents=True)
    client = Path(shutil.copy(host, out))
    env = os.environ.copy()
    env.pop('MHWI_PACKED_MODEL_ROOT', None)
    statuses = ['unconfigured', 'loaded', 'unreadable', 'invalid', 'base_mismatch']
    arm = resource('m', 'arm')
    body = resource('f', 'body')

    def shape_at(model):
        disk = native / model
        disk.parent.mkdir(parents=True, exist_ok=True)
        return disk.with_suffix('.mhwishape')

    def check(model, status, errors=(), mesh=0):
        offline = subprocess.run([checker, native, '--mesh', model, str(mesh)], env=env,
                                 capture_output=True, encoding='utf-8')
        assert offline.returncode == bool(errors), offline
        assert offline.stdout.strip() == f'{status} {model} LOD0/{mesh}', offline
        healthy = arm if '/body/' in model else body
        api = subprocess.check_output([client, model, str(mesh), healthy], env=env, encoding='utf-8').splitlines()
        assert api[0] == f'mesh {statuses.index(status)}', api
        actual = {(int(line.split(' ', 2)[1]), Path(line.split(' ', 2)[2])) for line in api[1:]}
        expected = {(statuses.index(code), Path(path)) for code, path in errors}
        assert actual == expected, (actual, expected)
        offline_errors = set()
        for line in offline.stderr.splitlines():
            if line.startswith('  '):  # Target and LOD line following the diagnostic.
                continue
            code, detail = line.split(' ', 1)
            path, _, _ = detail.partition(': ')
            offline_errors.add((statuses.index(code), Path(path)))
        assert offline_errors == expected, offline

    models = [resource(sex, part) for sex in 'fm' for part in ('body', 'arm', 'wst', 'helm', 'leg')]
    for model in models:
        shape_at(model).write_bytes(container({0: stock_shape(index, model).encode()}))
    (native / 'unrelated.mhwishape').write_text('invalid', encoding='ascii')
    for model in models:
        check(model, 'loaded')
    file = shape_at(arm)
    stock = file.read_bytes()
    file.unlink()
    check(arm, 'unconfigured')
    file.write_bytes(stock)
    disk = native / arm
    raw = (chunk / arm).read_bytes()
    table, vb, ib = struct.unpack_from('<3Q', raw, 72)
    stride = raw[table + 14]
    for offset, size in ((vb, stride), (ib, 2)):
        changed = bytearray(raw)
        changed[offset:offset+2*size] = raw[offset+size:offset+2*size] + raw[offset:offset+size]
        assert changed != raw
        disk.write_bytes(changed)
        check(arm, 'base_mismatch', [('base_mismatch', file)])
    disk.write_bytes(b'unreadable geometry')
    check(arm, 'unreadable', [('unreadable', file)])
    disk.unlink()
    file.write_bytes(container({0: split_blocks(stock)[0].replace(b'"lift" all', b'"lift" broken')}))
    check(arm, 'invalid', [('invalid', file)])
    header, payload = split_blocks(stock)[0].split(b'\n', 1)
    for field in (3, 4, 5, 6, 7, 8, 9, 10, 11, 12):
        columns = header.split()
        columns[field-1] = str(int(columns[field-1]) + 1).encode()
        file.write_bytes(container({0:b' '.join(columns) + b'\n' + payload}))
        check(arm, 'base_mismatch', [('base_mismatch', file)])
    file.write_bytes(stock)

    # A different loose model in the same directory can be the only match.
    other = disk.with_name('alternative.mod3')
    other_model = other.relative_to(native).as_posix()
    for reverse in (False, True):
        ordered = [(disk, raw if reverse else changed), (other, changed if reverse else raw)]
        for path, content in (reversed(ordered) if reverse else ordered):
            path.write_bytes(content)
        errors = [] if reverse else [('base_mismatch',file)]
        check(arm, 'loaded' if reverse else 'base_mismatch', errors)
        check(other_model, 'unconfigured', errors)
        (other if reverse else disk).write_bytes(raw)
        check(arm, 'loaded')
        check(other_model, 'unconfigured')
        other.unlink()
        disk.unlink()
    # A standalone V3 is diagnostic only; retain all healthy targets.
    twin = file.with_name('second.mhwishape')
    twin.write_bytes(b'MHWI_EQUIPMENT_V3 ' + split_blocks(stock)[0])
    check(arm, 'loaded', [('invalid',twin)])
    selected = subprocess.run([checker,native,file],capture_output=True,encoding='utf-8',env=env)
    assert selected.returncode == 1 and arm in selected.stdout and twin.name in selected.stderr and 'legacy V3' in selected.stderr
    twin.unlink()
    backup = file.with_suffix('.txt')
    backup.write_bytes(stock)
    disk.write_bytes(raw)
    selected = subprocess.run([checker, native, backup], capture_output=True, encoding='utf-8', env=env)
    assert selected.returncode == 1 and not selected.stdout and backup.name in selected.stderr, selected
    disk.unlink()
    unknown = arm.replace('pl001_0000', 'plunknown')
    unverified = shape_at(unknown)
    unverified.write_bytes(stock)
    check(unknown, 'unreadable', [('unreadable', unverified)])
    # External stock geometry also supplies models absent from the shipped index.
    extracted = out / 'extracted'
    original = extracted / unknown
    original.parent.mkdir(parents=True)
    original.write_bytes(raw)
    env['MHWI_PACKED_MODEL_ROOT'] = str(extracted)
    check(unknown, 'loaded')
    print('PASS V4 pairing: ten original slots, replacement precedence, ordered geometry, '
          'same-name model in both orders, legacy rejection, statuses, diagnostic paths and healthy weights')


if __name__ == '__main__':
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
