"""Inspect WSU 1.4.7 mesh replacements against a measured Windows NG survey.

Provide the output of RemeasureWhiterun and an installed WSU mod directory.
Requires PyNifly and NumPy. All data are measured from local meshes.
"""
from pathlib import Path
from collections import Counter
import argparse
import csv
import mmap
import sys
import tempfile

import numpy as np

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--data", type=Path, required=True)
parser.add_argument("--tools", type=Path, required=True)
parser.add_argument("--pynifly", type=Path, required=True)
parser.add_argument("--wsu", type=Path, required=True)
parser.add_argument("--survey", type=Path, required=True)
parser.add_argument("--out", type=Path, required=True)
args = parser.parse_args()
sys.path[:0] = [str(p.resolve()) for p in (args.tools, args.pynifly)]
from FindWindows import Meshes, records, fields, rotation, string
from pyn.pynifly import NifFile

args.out.mkdir(exist_ok=True, parents=True)
if not __debug__:
    parser.error("Enable assertion checks for geometry verification.")


def load(folder, name):
    with (folder / (name + ".tsv")).open(encoding="utf-8-sig", newline="") as fp:
        return list(csv.DictReader(fp, delimiter="\t"))


def write(name, items):
    with (args.out / (name + ".tsv")).open("w", encoding="ascii", newline="") as fp:
        writer = csv.DictWriter(fp, list(items[0]), delimiter="\t", lineterminator="\n")
        writer.writeheader()
        writer.writerows(items)


def plugin(path, ids=None):
    with path.open("rb") as fp, mmap.mmap(fp.fileno(), 0, access=mmap.ACCESS_READ) as db:
        for kind, fid, flags, pos, cell, world in records(db, 0, len(db)):
            if kind not in (b"STAT", b"MSTT") or (ids is not None and fid not in ids):
                continue
            values = dict(fields(db, pos))
            if b"MODL" not in values or b"EDID" not in values:
                continue
            edid = string(values[b"EDID"]).lower()
            rel = Path(string(values[b"MODL"]).lower().replace("/", "\\").removeprefix("meshes\\"))
            yield (fid, edid, rel)


def shapes(path):
    nif = NifFile(str(path.resolve()))
    result = []
    for shape in nif.shapes:
        points = np.asarray(shape.verts, dtype=float)
        if not len(points):
            continue
        node = shape
        while node is not None:
            transform = node.transform
            points = points @ np.array([r[:] for r in transform.rotation]).T * transform.scale + transform.translation[:]
            node = node.parent
        texture = Path(shape.textures.get("Diffuse", "").lower()).name
        tris = np.asarray(shape.tris, dtype=np.int64)
        if len(tris):
            result.append((shape.name, texture, points[tris]))
    return result


def ray(tris, p, n):
    """Intersect the complete inward/outward line against triangles on a vertical panel."""
    triangles = tris - p
    z = triangles[:, :, 2]
    x = triangles @ np.array([-n[1], n[0], 0])
    a, b, c = x.T
    d, e, f = z.T
    area = (e-f)*(a-c) + (c-b)*(d-f)
    den = np.where(abs(area) < 1e-5, 1., area)
    u = ((e-f)*(-c) + (c-b)*(-f)) / den
    w = ((f-d)*(-c) + (a-c)*(-f)) / den
    mask = (abs(area) > 1e-5) & (u >= -1e-5) & (w >= -1e-5) & (u + w <= 1+1e-5)
    return (np.einsum("ij,ijk->ik", np.stack([u, w, 1-u-w], 1), triangles) @ n)[mask]


def pose(r):
    R = rotation(*[float(r["ref_r"+k]) for k in "xyz"])
    scale = float(r["ref_scale"])
    p = R.T @ np.array([float(r[k]) - float(r["ref_"+k]) for k in "xyz"]) / scale
    n = R.T @ np.array([float(r["nx"]), float(r["ny"]), 0])
    x = np.array([-n[1], n[0], 0]) * float(r["w"]) / scale
    z = np.array([0, 0, float(r["h"])]) / scale
    return p, n, x, z


def intersect(meshes, p, n):
    return sorted(set((round(float(d), 4), tx, name) for name, tx, faces in meshes for d in ray(faces, p, n) if abs(d) < 20))


inside = load(args.survey, "Windows-subset")
street = load(args.survey, "Exterior-subset")
kits = {int(r["base"], 16) for r in inside + street}
vanilla = {fid: (name, model) for fid, name, model in plugin(args.data / "Skyrim.esm", kits)}
replacements = {name: (fid, model) for fid, name, model in plugin(args.wsu / "Window Shadows Ultimate.esp")}
swaps = {}
for line in (args.wsu / "WSU_SWAP.ini").read_text(encoding="utf-8-sig").splitlines():
    if "|" in line and not line.startswith(";"):
        parts = line.lower().strip().split("|")
        swaps[parts[0]] = parts[1]
for row in street:
    assert vanilla[int(row["base"], 16)][0] not in swaps
ids = sorted({int(r["base"], 16) for r in inside})
vanilla_archive = Meshes(args.data, [], [])
models = []
for base in ids:
    edid, model = vanilla[base]
    wsu_id, wsu_model = replacements[swaps[edid]]
    assert wsu_model == model.with_name("ws_" + model.name)
    fixture = args.wsu / "meshes" / wsu_model
    with tempfile.TemporaryDirectory(dir=args.out) as temp:
        stockfile = Path(temp) / "original.nif"
        stockfile.write_bytes(vanilla_archive.load(str(model)))
        original = shapes(stockfile)
    swapped = shapes(fixture)
    rows = [r for r in inside if int(r["base"], 16) == base]
    print(f"{base:08X} {edid} {len(rows)} panes; WSU static {wsu_id:08X}")
    glass = []
    masks = []
    traces = []
    blocked = []
    for row in rows:
        p, n, w, h = pose(row)
        hit = []
        back = []
        for x, y in [(x, y) for x in (0., -.30, .30) for y in (0., -.30, .30)]:
            q = p + w*x + h*y
            results = intersect(swapped, q, n)
            front = [d for d, tx, _ in results if tx == "wrwindows01.dds"]
            rear = [d for d, tx, _ in results if tx == "wrwindows01_mask.dds"]
            other = [tx for d, tx, _ in results if d <= 0. and not tx.startswith("wrwindows01")]
            if other:
                blocked.extend(other)
            if not front or not rear:
                print("miss", edid, row["ref"], x, y, results)
                continue
            hit.append(min(front))
            back.append(min(rear))
        glass.extend(hit)
        masks.extend(back)
        traces.append(dict(cell=row["cell"], ref=row["ref"], base=row["base"], x=row["x"], y=row["y"],
                           z=row["z"], samples=len(hit), closest=min(hit), furthest=max(hit),
                           mask_closest=min(back), mask_furthest=max(back)))
    print("  depths", min(glass), max(glass), "mask", min(masks), max(masks), "blocked", Counter(blocked))
    print("  fractions", Counter(round(d, 2) for d in glass).most_common(5))
    assert not blocked
    assert all(abs(a-b-1.5) < .002 for a,b in zip(masks,glass,strict=True))
    models.extend(traces)
write("samples", models)

def extra_overrides(path):
    """Count direct form overrides and detect added references to the eight WSU kits."""
    import struct
    with path.open("rb") as fp, mmap.mmap(fp.fileno(), 0, access=mmap.ACCESS_READ) as db:
        masters = [string(v).lower() for k, v in fields(db, 0) if k == b"MAST"] + [path.name.lower()]
        assert masters[0] == "skyrim.esm"
        index = masters.index("window shadows ultimate.esp")
        targets = {replacements[swaps[vanilla[base][0]]][0] & 0xffffff for base in ids}
        keys = {int(r["ref"], 16) for r in inside} | {int(r["shell"], 16) for r in street}
        rooms = {int(r["cell"], 16) for r in inside} | {0x4A376}
        found = 0
        for kind, form, flags, location, cell, world in records(db, 0, len(db)):
            if kind != b"REFR":
                continue
            assert form not in keys, (hex(form), path.name)
            if cell not in rooms:
                continue
            found += 1
            values = dict(fields(db, location))
            if b"NAME" in values:
                base = struct.unpack_from("<I", values[b"NAME"])[0]
                assert base not in kits and (base >> 24 != index or (base & 0xffffff) not in targets), (hex(form), hex(base))
        print(f"{path.name}: {found} records in rooms, no targeted reference overrides or extra kits.")


for path in args.wsu.glob("Window Shadows Ultimate*.esp"):
    extra_overrides(path)

summary = []
for base in ids:
    rows = [r for r in models if int(r["base"], 16) == base]
    assert all(r["samples"] == 9 for r in rows)
    nearest = min(r["closest"] for r in rows)
    assert nearest >= -.36
    depth = 0. if nearest >= .6 else .95
    summary.append(dict(base=f"{base:08X}", model=vanilla[base][0], panes=len(rows), hits=9*len(rows),
                        min_front=nearest, max_front=max(r["furthest"] for r in rows),
                        depth=depth, clearance=round(nearest+depth, 4)))
write("depths", summary)
print("Total", sum(r["hits"] for r in summary), "WSU intersections.")

