"""Stage fixed V3 samples and their Blender references beside the supplied MOD3s."""
import json
from pathlib import Path
from shutil import copyfile
import sys


fixtures = Path(__file__).resolve().parent / "fixtures" / "v3"
examples = Path(__file__).resolve().parents[2] / "examples"
stock, out = map(Path, sys.argv[1:3])


def install(root, source, model, shape, *, example=None):
    folder = root / model.parent
    folder.mkdir(parents=True, exist_ok=True)
    copyfile(source / model, root / model)
    copyfile(examples / example if example else fixtures / shape, folder / shape)
    name = Path(shape).with_suffix(".f32")
    copyfile(fixtures / name, folder / name)


def equipment_model(sex, part, appearance):
    return Path(f"pl/{sex}_equip/pl{appearance}/{part}/mod/{sex}_{part}{appearance}.mod3")


for row in json.loads((fixtures / "exports.json").read_text(encoding="utf-8")):
    name = Path(row["output"]).name
    example = "m_arm001_0000-lod0-1.mhwishape" if name == "m_arm-1.mhwishape" else None
    install(out / "new", stock, Path(row["model"]), name, example=example)
copyfile(fixtures / "exports.json", out / "new" / "exports.json")

parts = ("helm", "body", "arm", "wst", "leg")
for sex in ("m", "f"):
    for part in parts:
        install(out / "ten", stock, equipment_model(sex, part, "001_0000"), f"{sex}-{part}.mhwishape")

chainmail = "f_body014_0000-lod0-0.mhwishape"
install(out / "chainmail", stock, equipment_model("f", "body", "014_0000"), chainmail, example=chainmail)
