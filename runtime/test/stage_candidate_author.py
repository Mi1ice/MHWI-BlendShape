"""Copy only checksum-matched private fixtures. This never writes to the game directory."""
import csv, hashlib, shutil, struct, sys
from pathlib import Path
manifest, output = map(Path,sys.argv[1:])
output=output.resolve()
keys={"arm":(0,"Backhair_short"),"body":(0,"Breast_small_____胸_小"),"wst":(0,"Breast_small_____胸_小"),"helm":(2,"vrc.v_aa"),"leg":(0,"键 1")}
inputs=list(csv.DictReader(manifest.open(encoding="utf-8-sig")))
for row in inputs:
    src=Path(row["Path"])
    if hashlib.sha256(src.read_bytes()).hexdigest().lower()!=row["Hash"].lower():raise ValueError(src)
    native=next(p for p in src.parents if p.name.lower()=="nativepc")
    if output.is_relative_to(native.parent.resolve()):raise ValueError("choose an offline output directory")
    dest=output/src.relative_to(native)
    dest.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(src,dest)
    part=src.parent.parent.name
    if part not in keys or not src.name.endswith("-lod0-%d.mhwishape"%keys[part][0]):continue
    lines=iter(src.read_text(encoding="utf-8").splitlines());header=next(lines).split()
    vertices,count=int(header[8]),int(header[-1])
    # Sparse file contains zeros for inactive keys. Only the selected key's
    # independent reference is used in this five-target acceptance case.
    with dest.with_suffix(".f32").open("wb") as f:
        f.truncate(vertices*12*count)
        for ordinal in range(count):
            name,definition=next(lines).rsplit('" ',1);name=name[1:]
            match=name==keys[part][1]
            if match:
                dest.with_suffix(".active-key").write_text(str(ordinal))
                reference=bytearray(vertices*12)
            if definition=="indexed":
                for line in lines:
                    if line=="end":break
                    if match:
                        v,x,y,z=line.split();struct.pack_into("<3f",reference,int(v)*12,float(x),float(y),float(z))
            else:
                mode,x,y,z=definition.split();assert mode=="all" and next(lines)=="end"
                if match:reference=struct.pack("<3f",float(x),float(y),float(z))*vertices
            if match:f.seek(ordinal*vertices*12);f.write(reference)
    assert dest.with_suffix(".active-key").exists()
assert len(list(output.rglob("*.active-key")))==5
print("PASS private 004 asset digests",len(inputs),"active records",5)
