# SPDX-License-Identifier: GPL-3.0-or-later
"""Recalculate the three castle views that face cliffs in Dawnguard.

Run alongside FindWindows, WindowSun and WindowShelter. Supply the game's
Data directory, a folder of merged or expansion-only maps, and a separate
output folder. Requires NumPy, embreex, lz4 and PyNifly on the import path.
"""
import argparse
import csv
import io
import mmap
from pathlib import Path
import struct
import tempfile

import numpy as np
from embreex.mesh_construction import TriangleMesh
from embreex.rtcore_scene import EmbreeScene

import FindWindows as F
import WindowShelter as rain
import WindowSun as sun

# Interior cell, placed tower, previous projection Z, measured clearance.
# Only the origin in the destination world changes. The dungeon pair uses
# a single camera, so the height difference between its panes must survive.
TOWERS = {
    "02013AE6": ("02000803", "0200DD64", -11181.6386719, 1344.0),
    "02018826": ("0200285A", "0200DD5F", -11191.6386719, 768.0),
    "02018827": ("0200285A", "0200DD5F", -11315.6386719, 768.0),
}
FILES = ("Windows.tsv", "Exterior.tsv", "Sun.tsv", "Shelter.tsv")


def placed_rotation(angles):
    # NiMatrix3::SetEulerAnglesXYZ applies Z first to a column vector.
    # Invert the reverse product. Pure yaw keeps the ordinary survey fit.
    return F.rotation(*(-np.asarray(angles))).T


def key(row):
    return tuple(row[col] for col in rain.KEY)


def references(data, buildings):
    """Include the nearby landscape statics omitted by the architecture scan."""
    extra = {}
    world = buildings.world
    for number, master in enumerate(("Skyrim.esm", "Update.esm", "Dawnguard.esm")):
        with (data / master).open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as db:
            mods = [world.mods[F.string(v).lower()] for k, v in F.fields(db, 0) if k == b"MAST"] + [number]

            def resolve(value):
                return (mods[value >> 24] << 24) | (value & 0xFFFFFF) if value else 0

            for tag, fid, flags, pos, cell, owner in F.records(db, 0, len(db)):
                if tag in (b"STAT", b"MSTT"):
                    path = F.string(dict(F.fields(db, pos)).get(b"MODL", b"")).lower()
                    path = path.replace("/", "\\").removeprefix("meshes\\")
                    if path.startswith(("landscape\\mountain", "landscape\\rock", "landscape\\ice")) and "lod" not in path:
                        extra[resolve(fid)] = path
                elif number == 2 and tag == b"REFR" and cell and owner == 0x3C and not flags & 0x820:
                    fields = dict(F.fields(db, pos))
                    if b"NAME" not in fields or b"DATA" not in fields:
                        continue
                    base = resolve(F.u32(fields[b"NAME"]))
                    if base not in extra or resolve(fid) in world.refs:
                        continue
                    x, y, z, rx, ry, rz = struct.unpack_from("<6f", fields[b"DATA"])
                    scale = struct.unpack_from("<f", fields[b"XSCL"])[0] if b"XSCL" in fields else 1.
                    yield F.Ref(resolve(fid), resolve(cell), 0x3C, base, np.array([x,y,z]),
                                (rx,ry,rz), scale, 0, (), True), extra[base]


def apertures(rows, shelters):
    def vec(row, axes):
        return np.array([float(row[k]) for k in axes])
    a, b = (rows[k] for k in ("02018826", "02018827"))
    # Keep the effective scale of the shared view used by Wall::fit.
    n = vec(a, ("nx","ny"))
    m = vec(a, ("NX","NY"))
    t = np.array([-n[1], n[0]])
    u = np.array([-m[1], m[0]])
    scale = (vec(b,"XY")-vec(a,"XY")) @ u / ((vec(b,"xy")-vec(a,"xy")) @ t)
    if not .82 < scale < .84:
        raise ValueError("Unexpected dungeon tower spacing")
    rotation = np.column_stack([m,u]) @ np.stack([n,t])
    for ref, row in rows.items():
        normal = np.r_[vec(row, ("NX","NY")),0.]
        normal /= np.linalg.norm(normal)
        center = vec(row,"XYZ")
        size = 1.
        if row["cell"] == a["cell"]:
            delta = (vec(row,"xyz") - (vec(a,"xyz")+vec(b,"xyz"))*.5)*scale
            center = (vec(a,"XYZ")+vec(b,"XYZ"))*.5 + np.r_[rotation @ delta[:2],delta[2]]
            size = scale
        yield ref, (center, normal, 21.6*size, 92.2*size, shelters[key(row)]["shell"])


def bake(data, windows, shelters, sunlight):
    openings = dict(apertures(windows, shelters))
    with tempfile.TemporaryDirectory() as temp:
        b = rain.Buildings(data, Path(temp), expansions=True)
        b.archive.roots = []
        refs = [(r,b.world.meshes[r.base]) for r in b.placed[0x3C]]
        refs.extend(references(data,b))
        for ref, aperture in openings.items():
            center, normal, width, height, shell = aperture
            meshes = []
            scene = EmbreeScene()
            overhead = []
            included = set()
            for r, name in refs:
                if r.initially_disabled:
                    continue
                if np.max(np.abs(r.xyz-center)) > 8000 and r.fid != int(shell,16):
                    continue
                local, _ = b.local(name)
                if not len(local):
                    continue
                t = local @ placed_rotation(r.angles).T * r.scale + (r.xyz-center)
                lo, hi = t.min(axis=1), t.max(axis=1)
                near = np.all((lo <= sun.RANGE+128) & (hi >= -sun.RANGE-128), axis=1)
                if not near.any():
                    continue
                meshes.append(TriangleMesh(scene, np.ascontiguousarray(t[near], dtype=np.float32)))
                included.add(r.fid)
                cover = np.all((lo <= [460,460,500]) & (hi >= [-460,-460,-150]), axis=1)
                if cover.any():
                    overhead.append(t[cover]+center)
            required = {int(shell,16)}
            required.update({0x02008422,0x0200B188} if ref=="02013AE6" else {0x020081AD})
            if not required.issubset(included) or b.missing:
                raise ValueError(f"Incomplete scenery for {ref}: {required-included} {b.missing}")
            t = np.concatenate(overhead)
            cross = np.cross(t[:,1]-t[:,0],t[:,2]-t[:,0])
            t = t[(np.abs(cross[:,2])>.2*np.linalg.norm(cross,axis=1)) & (np.abs(cross[:,2])>.5)]
            with np.errstate(invalid="ignore", divide="ignore"):
                cover = rain.measure(t,t.min(axis=1),t.max(axis=1),aperture)
            row = windows[ref]
            mask = sun.visibility(scene,center,aperture,row["material"])
            if len(mask)!=221 or int(mask,16)<0 or cover[-1]!=shell:
                raise ValueError("Invalid exposure data")
            shelters[key(row)].update(zip("rain snow cover reach height clear shell".split(), cover, strict=True))
            sunlight[key(row)]["visibility"] = mask
            print(ref, len(included), "statics", cover[2], "sky", sum(int(c,16) for c in mask))


def generate(data, source, dest):
    if source.resolve()==dest.resolve():
        raise ValueError("Use a separate output folder")
    tables = {name:(source/name).read_bytes() for name in FILES}
    selected = {}
    for name, raw in tables.items():
        rows = csv.DictReader(io.StringIO(raw.decode("utf-8-sig")), delimiter="\t")
        subset = [q for q in rows if q["ref"] in TOWERS]
        if name=="Exterior.tsv":
            if subset:
                raise ValueError("A street pair already uses this opening")
            continue
        if len(subset)!=3 or {q["ref"] for q in subset}!=TOWERS.keys():
            raise ValueError("Expected three unique entries in "+name)
        selected[name] = {key(q):q for q in subset}
    win = {r["ref"]:r for r in selected["Windows.tsv"].values()}
    shelters, sunlight = selected["Shelter.tsv"], selected["Sun.tsv"]
    for ref,row in win.items():
        cell, shell, original, up = TOWERS[ref]
        value = float(row["Z"])
        if (row["cell"]!=cell or row["base"]!="02009B7F" or row["status"]!="outward" or
                shelters[key(row)]["shell"]!=shell or min(abs(value-original),abs(value-original-up))>.0001):
            raise ValueError("Unexpected castle placement "+ref)
        row["Z"] = f"{original+up:.7f}"
    bake(data,win,shelters,sunlight)
    dest.mkdir(exist_ok=True,parents=True)
    for name,raw in tables.items():
        lines = raw.splitlines(keepends=True)
        if name in selected:
            columns = lines[0].decode("utf-8-sig").strip().split("\t")
            for i, line in enumerate(lines[1:],1):
                fields = line.rstrip(b"\r\n").decode().split("\t")
                if fields[columns.index("ref")] in TOWERS:
                    k = key(dict(zip(columns,fields,strict=True)))
                    lines[i] = "\t".join(selected[name][k].values()).encode()+line[len(line.rstrip(b"\r\n")):]
        (dest/name).write_bytes(b"".join(lines))


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data",type=Path)
    parser.add_argument("source",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    generate(args.data,args.source,args.output)
