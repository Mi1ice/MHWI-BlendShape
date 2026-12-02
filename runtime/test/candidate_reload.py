"""Run each public reload in a separate WARP process with a private author directory."""
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

host, chainmail, output = map(Path, sys.argv[1:])
failed = []
for change in ("same", "delta"):
    for timing in ("before-first", "after-first"):
        name = f"reload-{change}-{timing}"
        with TemporaryDirectory(dir=output) as temp:
            root = Path(temp) / "native"
            shutil.copytree(chainmail, root)
            shape, = root.rglob("*.mhwishape")
            payload = shape.read_bytes()
            if change == "same":
                reference = shape.with_suffix(".f32").read_bytes()
            else:
                header = payload.splitlines()[0]
                vertices = int(header.split()[8])
                assert [line for line in payload.splitlines() if line.startswith(b'"')] == [b'"up" indexed', b'"patch" indexed']
                payload = header + b'\n"up" all 0 8 0\nend\n"patch" all -2 0 3\nend\n'
                reference = (struct.pack("<3f", 0, 8, 0) * vertices +
                             struct.pack("<3f", -2, 0, 3) * vertices)
            shape.with_name("next.fixture").write_bytes(payload)
            shape.with_name("next.f32").write_bytes(reference)
            result = subprocess.run([host, root, shape], env={**os.environ, "MHWI_WARP_RELOAD": timing},
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            (output / f"{name}.log").write_bytes(result.stdout)
            print(name, result.stdout.decode(errors="replace"), flush=True)
            if result.returncode:
                failed.append(name)
if failed:
    sys.exit("Failed: " + ", ".join(failed))
