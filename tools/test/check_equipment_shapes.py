"""Exercise the compiled reader with real exports and corrupt copies in a temporary directory."""
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile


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
files = [folder/row['output'] for row in report]
rows = run('five slots and shared names', folder, files, loaded=len(files)).splitlines()
for case in report:
    h = case['header']
    keys = '"lift" "拉伸" "corner"' if case == report[0] else '"lift"'
    model = case['model']
    slot = {'arm':'arms', 'helm':'head', 'body':'body', 'leg':'legs', 'wst':'waist'}[Path(model).parts[-3]]
    assert f'{slot} {model} LOD0/{h[2]} record {h[3]} vertices {h[8]} {keys}' in rows

arm = files[0]
model = report[0]['model']
text = arm.read_text(encoding='utf-8')
header, payload = text.split('\n', 1)
with tempfile.TemporaryDirectory(dir=folder) as temp:
    temp = Path(temp)
    test_arm = temp / report[0]['output']
    test_arm.parent.mkdir(parents=True)
    path = temp / model
    shutil.copyfile(folder / model, path)
    test_arm.write_text(text, encoding='utf-8')
    duplicate = test_arm.with_name('second-author.mhwishape')
    duplicate.write_text(text.replace('"lift"', '"second author"'), encoding='utf-8')
    run('duplicate target', temp, [test_arm], error=[duplicate.name, 'conflicting', model, 'LOD0/1'], loaded=0)
    duplicate.unlink()

    def reject(label, content, reason):
        test_arm.write_text(content, encoding='utf-8')
        run(label, temp, [test_arm], error=[test_arm.name, reason], loaded=0)

    reject('duplicate-key', text.replace('"corner"', '"lift"'), 'duplicate key lift')
    reject('vertex-range', text.replace('\n0 ', '\n1314 ', 1), 'lift: vertex 1314 outside [0,1314)')
    reject('short-file', text[:text.index('"corner"')], 'invalid key 2')
    reject('two-targets', text + files[1].read_text(encoding='utf-8'), 'unexpected trailing data')
    for field, label in [(3,'physical-record'), (4,'stream-offset'), (5,'vertices-before'), (6,'index-base'), (7,'first-index')]:
        tokens = header.split()
        tokens[field] = str(int(tokens[field])+1)
        reject(label, ' '.join(tokens)+'\n'+payload, 'record or range')

    test_arm.write_text(text, encoding='utf-8')
    raw = path.read_bytes()
    vb, ib = struct.unpack_from('<2Q', raw, 80)
    for label, offset, width in [('ordered positions', vb+133840, 32), ('topology', ib+2*11130, 2)]:
        changed = bytearray(raw)
        changed[offset:offset+2*width] = raw[offset+width:offset+2*width] + raw[offset:offset+width]
        assert raw != changed
        path.write_bytes(changed)
        run(label, temp, [test_arm], error=[test_arm.name, label, model, 'LOD0/1'], loaded=0)
