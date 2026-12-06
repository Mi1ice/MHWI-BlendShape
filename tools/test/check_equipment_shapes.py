"""Exercise the compiled reader with real exports and corrupt copies in a temporary directory."""
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
sys.path.insert(0,str(Path(__file__).resolve().parents[2] / 'runtime/test'))
from v4_fixtures import container, split_blocks


def run(label, root, files, *, error=None, loaded=None):
    cmd = [checker, root, *files]
    p = subprocess.run(cmd, capture_output=True, encoding='utf-8')
    print(label, p.returncode, p.stdout, p.stderr, sep='\n')
    assert p.returncode == (1 if error else 0)
    if error:
        assert all(text in p.stderr for text in error), p.stderr
    if loaded is not None:
        assert len(p.stdout.splitlines()) == loaded
    return p.stdout


checker, folder = map(Path, sys.argv[1:])
report = json.loads((folder/'exports.json').read_text(encoding='utf-8'))
files = [(folder/row['model']).with_suffix('.mhwishape') for row in report]
rows = run('five slots and shared names', folder, files, loaded=len(files)).splitlines()
for case in report:
    h = case['header']
    keys = '"lift" "拉伸" "corner"' if case == report[0] else '"lift"'
    model = case['model']
    slot = {'arm':'arms', 'helm':'head', 'body':'body', 'leg':'legs', 'wst':'waist'}[Path(model).parts[-3]]
    assert f'{slot} {model} LOD0/{h[2]} record {h[3]} vertices {h[8]} {keys}' in rows

arm = files[0]
model = report[0]['model']
text = split_blocks(arm.read_bytes())[1].decode().replace('\r\n','\n')
header, payload = text.split('\n', 1)
with tempfile.TemporaryDirectory(dir=folder) as temp:
    temp = Path(temp)
    test_arm = (temp / model).with_suffix('.mhwishape')
    test_arm.parent.mkdir(parents=True)
    path = temp / model
    shutil.copyfile(folder / model, path)
    test_arm.write_bytes(container({1:text.encode()}))
    # A repeated ordinal invalidates the whole directory index.
    duplicate = container({0:text.encode(),1:text.encode()}).replace(b'\n0 ',b'\n1 ',1)
    test_arm.write_bytes(duplicate)
    run('duplicate target',temp,[test_arm],error=[test_arm.name,'ordinal'],loaded=0)

    def reject(label, content, reason):
        test_arm.write_bytes(container({1:content.encode()}))
        run(label, temp, [test_arm], error=[test_arm.name, reason], loaded=0)

    reject('duplicate-key', text.replace('"corner"', '"lift"'), 'duplicate key lift')
    reject('vertex-range', text.replace('\n0 ', '\n1314 ', 1), 'lift: vertex 1314 outside [0,1314)')
    reject('short-file', text[:text.index('"corner"')], 'invalid key 2')
    reject('two-targets', text + next(iter(split_blocks(files[1].read_bytes()).values())).decode(), 'unexpected trailing data')
    for field, label in [(3,'physical-record'), (4,'stream-offset'), (5,'vertices-before'), (6,'index-base'), (7,'first-index')]:
        tokens = header.split()
        tokens[field-1] = str(int(tokens[field-1])+1)
        reject(label, ' '.join(tokens)+'\n'+payload, 'record or range')

    test_arm.write_bytes(container({1:text.encode()}))
    raw = path.read_bytes()
    vb, ib = struct.unpack_from('<2Q', raw, 80)
    for label, offset, width in [('ordered positions', vb+133840, 32), ('topology', ib+2*11130, 2)]:
        changed = bytearray(raw)
        changed[offset:offset+2*width] = raw[offset+width:offset+2*width] + raw[offset:offset+width]
        assert raw != changed
        path.write_bytes(changed)
        run(label, temp, [test_arm], error=[test_arm.name, label, model, 'LOD0/1'], loaded=0)

    path.write_bytes(raw)
    good = split_blocks(arm.read_bytes())
    assert set(good) == {0, 1}
    test_arm.write_bytes(container({0:good[0], 1:b'bad block\n'}))
    rows = run('isolated invalid block',temp,[test_arm],error=['invalid V4 block','LOD0/1'],loaded=1)
    assert 'LOD0/0' in rows

    # Pad complete legal blocks with bounded whitespace lines; the real disk limit applies.
    padding = (b' ' * 8191 + b'\n') * 2048
    large = container({i: data + padding for i,data in good.items()})
    assert 32 * 1024**2 < len(large) <= 64 * 1024**2
    test_arm.write_bytes(large)
    run('legal multi-block container over 32 MiB',temp,[test_arm],loaded=2)

    sibling = test_arm.with_name('independent.mhwishape')
    sibling.with_suffix('.mod3').write_bytes(raw)
    sibling.write_bytes(container({0:good[0]}))
    test_arm.write_bytes(large[:-1])
    rows = run('truncated container and healthy same-directory model',temp,[sibling],error=['length mismatch'],loaded=1)
    assert 'independent.mod3 LOD0/0' in rows

    test_arm.write_bytes(container({0:good[0], 1:b'x'*(32*1024**2+1)}))
    rows = run('oversize block',temp,[test_arm],error=['V4 block bytes','LOD0/1'],loaded=2)
    assert all('LOD0/0' in row for row in rows.splitlines())
    with test_arm.open('wb') as stream:
        stream.truncate(64*1024**2+1)
    run('oversize container',temp,[test_arm],error=['V4 container bytes'],loaded=1)

with tempfile.TemporaryDirectory(dir=folder) as single:
    native = Path(single)
    legacy = (native/model).with_suffix('.mhwishape')
    legacy.parent.mkdir(parents=True)
    legacy.write_bytes(b'MHWI_EQUIPMENT_V3 ' + text.encode())
    run('standalone V3 only',native,[legacy],error=[str(legacy),'legacy V3'],loaded=0)
    reply = run('V3 has no target claim',native,['--mesh',model,'1'],error=[str(legacy),'legacy V3'])
    assert reply.strip() == f'unconfigured {model} LOD0/1'
