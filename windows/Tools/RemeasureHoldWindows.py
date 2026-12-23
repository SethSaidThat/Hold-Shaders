# SPDX-License-Identifier: GPL-3.0-or-later
"""Add the Dunstad tavern and seven Whiterun sites to an existing Windows NG survey.

Run with the stock game Data folder, the four input tables and the accompanying
Windows NG survey tools. Requires NumPy, SciPy, lz4, PyNifly and embreex.
The output directory must be separate from the input. No game meshes are retained.
"""
import argparse
import csv
from functools import lru_cache
import io
import mmap
from pathlib import Path
import struct
import sys
import tempfile

import numpy as np
from scipy.optimize import linear_sum_assignment


# Interior cell, door pair, exterior building, approximate door-space scale,
# interior kit references. The scale here only selects the matching glass.
# The camera scale is derived separately from each measured pane.
SITES = (
    (0x7144C, 0x715D0, 0x715A9, 0x15DD4, .99, (0x715AF, 0x715B0)),
    (0x36ED6, 0x36EDD, 0x36EEC, 0x6B093, .95, (0x6B979,)),
    (0x165B7, 0x165C7, 0x1A6F7, 0x1CD26, .65, (0x5D1BC, 0x5D1C3)),
    (0x1605E, 0x16072, 0x1A6F4, 0x2CC60, .80, (0x5D63F,)),
    (0x1DB4E, 0x1DB63, 0x1DB52, 0x22E47, .65, (0x617D2, 0x617DB)),
    (0x15207, 0x15C2A, 0x3CF65, 0x7CD57, .70, (0x7CDA7, 0x7D68F)),
    (0x165AF, 0x16647, 0x56F99, 0x3CDEF, .60, (0x56FAD, 0x56FB2, 0x56FB9, 0x56FBB)),
    (0x165B2, 0x56F98, 0x506F9, 0x3DE2F, .70, (0x56E24, 0x56E30, 0x56E25, 0x56E2C)),
)
TABLES = ("Windows", "Exterior", "Shelter", "Sun")
KEY = "cell ref x y z".split()


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def fid(i):
    return f"{i:08X}"


def values(names, sequence, precision=7):
    return {k: f"{v:.{precision}f}" for k, v in zip(names.split(), sequence, strict=True)}


def placement(prefix, ref):
    return values(" ".join(prefix + "_" + k for k in "x y z rx ry rz scale".split()),
                  (*ref.xyz, *ref.angles, ref.scale), 9)


def key(row):
    return tuple(row[k] for k in KEY)


def runtime_key(row):
    # Match WindowTables::paneKey, including the float multiply and
    # std::lround's handling of negative coordinates and halfway points.
    xyz = np.array([row[k] for k in "xyz"], dtype=np.float32) * np.float32(100)
    rounded = np.sign(xyz) * np.floor(np.abs(xyz.astype(float)) + .5)
    return int(row["cell"], 16), int(row["ref"], 16), *map(int, rounded)


def guardhouse(world, data):
    # The general house scanner excludes dungeon kits. The guardhouse has one
    # glazed doorway under WRDungeon. Read only this static and its placement.
    with (data / "Skyrim.esm").open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as db:
        for tag, form, flags, offset, cell, space in F.records(db, 0, len(db)):
            if form not in (0x6B978, 0x6B979):
                continue
            fields = dict(F.fields(db, offset))
            if tag == b"STAT" and form == 0x6B978:
                name = F.string(fields[b"MODL"]).lower().replace("/", "\\").removeprefix("meshes\\")
                require(name.endswith("\\wrdunintcustomdoor01.nif"), name)
                world.meshes[form] = name
            elif tag == b"REFR" and form == 0x6B979:
                base = F.u32(fields[b"NAME"])
                require(base == 0x6B978 and cell == 0x36ED6 and space == 0 and
                        not flags & 0x820 and b"XESP" not in fields, "Unexpected guardhouse placement")
                transform = struct.unpack("<6f", fields[b"DATA"])
                scale = struct.unpack("<f", fields[b"XSCL"])[0] if b"XSCL" in fields else 1.
                world.refs[form] = F.Ref(form, cell, 0, base, np.array(transform[:3]),
                                         transform[3:], scale, 0, (), False)
    require(0x6B978 in world.meshes and 0x6B979 in world.refs, "Missing guardhouse kit")


def glass(buildings, name):
    from pyn.pynifly import NifFile
    buildings.path.write_bytes(buildings.archive.load(name))
    mesh = NifFile(str(buildings.path))
    panels, triangles = [], []
    for shape in mesh.shapes:
        texture = Path(shape.textures.get("Diffuse", "")).name.lower()
        if texture not in ("farmwindowinterior01.dds", "wrwindows01.dds"):
            continue
        v = np.asarray(shape.verts, dtype=float)
        faces = np.asarray(shape.tris, dtype=int)
        node = shape
        # A REFR replaces the root pose. Applying it again rotates the
        # Drunken Huntsman's alcove ninety degrees away from its wall.
        while node.parent is not None:
            t = node.transform
            v = v @ np.array([r[:] for r in t.rotation]).T * t.scale + t.translation[:]
            node = node.parent
        panels.extend(F.planar_panels(v, faces, texture))
        triangles.append(v[faces])
    require(panels, f"No glass in {name}")
    return panels, np.concatenate(triangles)


def front(p, faces):
    # Probe forward from just behind the glass. A slight lean in the exterior
    # mesh otherwise causes the live plane to disappear behind the lit texture.
    n = p.normal
    tangent = np.array([-n[1], n[0], 0.])
    starts = np.array([p.center - 6*n + p.w*x*tangent + [0, 0, p.h*z]
                       for x in (-.28, 0., .28) for z in (-.28, 0., .28)])
    ds = rain.trace(faces, starts, np.tile(n, (len(starts), 1))) - 6
    require(np.count_nonzero(abs(ds) < 5) >= 7, f"Glass probe failed at {p.center}")
    return max(1.1, ds[ds < 5].max() + .7)


def face_candidates(buildings):
    world = buildings.world

    @lru_cache(maxsize=18)
    def placed(form):
        ref = world.refs[form]
        panels, faces = glass(buildings, world.meshes[ref.base])
        faces = faces @ F.rotation(*ref.angles).T * ref.scale + ref.xyz
        return [(p, faces) for p in F.placed(panels, ref)]

    for cell, door, linked, shell, scale, kits in SITES:
        a, b, building = [world.refs[k] for k in (door, linked, shell)]
        require(a.cell == cell and not a.world and a.link == linked and b.link == door and
                b.world == building.world != 0 and a.base in world.doors and b.base in world.doors,
                f"Bad door pair {fid(door)}")
        angle, flags = F.bearing(a, b)
        require(not flags, f"Uncertain door orientation for {fid(door)}")
        rotation = F.rotation(0, 0, angle)
        inner = [v for kit in kits for v in placed(kit)]
        outer = placed(shell)
        require(all(p.ref.cell == cell and not p.ref.world for p, _ in inner), f"Wrong room {fid(cell)}")

        # Keep one-to-one assignments, including repeated lights on a common
        # wall. The predicted position is used only to select an actual face.
        scores = np.full((len(inner), len(outer)), np.inf)
        for i, (p, _) in enumerate(inner):
            n = rotation @ -p.normal
            prediction = b.xyz + scale * (rotation @ (p.center - a.xyz))
            for j, (q, _) in enumerate(outer):
                ratios = np.array([p.w / q.w, p.h / q.h])
                if n @ q.normal > .999 and .4 < ratios.min() and ratios.max() < 2.7:
                    scores[i, j] = np.linalg.norm(q.center - prediction) + 35 * np.linalg.norm(np.log(scale * ratios))
        ii, jj = linear_sum_assignment(scores)
        require(len(ii) == len(inner) and max(scores[ii, jj]) < 170, f"Bad facade fit {fid(cell)}")
        # Keep neighboring lights in their original kit order, nearest
        # doorway fit first. This also gives repeatable camera group anchors.
        def order(ij):
            i, j = ij
            p, q = inner[i][0], outer[j][0]
            predicted = b.xyz + scale * (rotation @ (p.center - a.xyz))
            return kits.index(p.ref.fid), np.linalg.norm(q.center - predicted)

        for i, j in sorted(zip(ii, jj), key=order):
            p, room_faces = inner[i]
            q, shell_faces = outer[j]
            yield a, p, front(p, room_faces), q, front(q, shell_faces)


def generate(buildings):
    world = buildings.world
    rows = {name: [] for name in TABLES}
    apertures = {}
    for door, p, bias, q, shell_bias in face_candidates(buildings):
        kit, shell = p.ref, q.ref
        style = "sash" if kit.base in (0x5ACF3, 0x5ACF4) else "diamond"
        # Keep the measured crown/waist extents. The profile mask trims the
        # frame and stops the live view covering the wood around an arch.
        point = p.center + bias * p.normal
        room = dict(cell=fid(kit.cell), door=fid(door.fid), linked=fid(door.link), ref=fid(kit.fid),
                    base=fid(kit.base), editor=world.cells[kit.cell], status="candidate", material=style)
        room.update(values("x y z nx ny w h", (*point, *-p.normal[:2], p.w, p.h)))
        room.update(values("X Y Z NX NY scale", (*q.center, *q.normal[:2], q.h/p.h)))
        room.update(placement("ref", kit))
        fields = dict(zip(KEY, key(room)))
        outside = dict(fields, world=fid(shell.world), shell=fid(shell.fid), base=fid(shell.base),
                       style=style, status="candidate", u0="0.0000000", u1="1.0000000")
        outside.update(values("X Y Z NX NY W H bias", (*q.center, *q.normal[:2], q.w, q.h, shell_bias)))
        outside.update(placement("shell", shell))
        triangles = buildings.local(world.meshes[shell.base])[0]
        structure = triangles @ F.rotation(*shell.angles).T * shell.scale + shell.xyz
        outside["reason"] = ext.street_access(structure, q.center, q.normal, q.w, q.h, shell_bias)
        require(outside["reason"] != "blocked", f"Covered exterior at {key(room)}")
        apertures[key(room)] = q.center, q.normal, q.w, q.h, fid(shell.fid)
        rows["Windows"].append(room)
        rows["Exterior"].append(outside)

    require(len(apertures) == 34, f"Expected 34 distinct apertures, found {len(apertures)}")
    buildings.fits = {k: {"exteriorRef": a[-1]} for k, a in apertures.items()}
    buildings.aperture = lambda row: apertures[key(row)]
    for cell, *_ in SITES:
        bank = [row for row in rows["Windows"] if row["cell"] == fid(cell)]
        print(world.cells[cell], len(bank), flush=True)
        roofs = buildings.nearby(bank)
        lo, hi = roofs.min(axis=1), roofs.max(axis=1)
        scene, meshes, origin = sun.geometry(buildings, bank)
        for row in bank:
            aperture = apertures[key(row)]
            cover = rain.measure(roofs, lo, hi, aperture)
            sky = sun.visibility(scene, origin, aperture, row["material"])
            shelter = dict(zip(KEY, key(row)))
            shelter.update(zip("rain snow cover reach height clear shell".split(), cover, strict=True))
            rows["Shelter"].append(shelter)
            rows["Sun"].append(dict(zip(KEY, key(row)), visibility=sky))
        del scene, meshes
    require(not buildings.missing, f"Missing meshes {buildings.missing}")
    return rows


def merge(tables, additions):
    result = {}
    for room, street, rain_row, sky in zip(*(additions[n] for n in TABLES), strict=True):
        require(key(room) == key(street) == key(rain_row) == key(sky), "Mismatched window keys")
        require(street["shell"] == rain_row["shell"], f"Wrong shelter at {key(room)}")
        require(all(0 <= float(rain_row[k]) <= 1 for k in ("rain", "snow")), "Invalid exposure")
        require(len(sky["visibility"]) == 221 and set(sky["visibility"]) <= set("0123456789ABCDEF"),
                f"Invalid sky mask at {key(room)}")
        require(all(room[k] == street[k] for k in ("X", "Y", "Z", "NX", "NY")),
                f"Misplaced street target at {key(room)}")
        require(street["style"] == room["material"] and 0 < float(street["bias"]) <= 6,
                f"Invalid exterior at {key(room)}")
    for name in TABLES:
        data = (tables / (name+".tsv")).read_bytes()
        require(data.endswith(b"\n"), f"Unterminated {name} table")
        reader = csv.DictReader(io.StringIO(data.decode("utf-8-sig")), delimiter="\t")
        current = list(reader)
        keys = {runtime_key(r) for r in current}
        extra = additions[name]
        new = {runtime_key(r) for r in extra}
        require(len(extra) == len(new) == 34 and not new & keys, f"Duplicate keys in {name}")
        if name in ("Windows", "Exterior"):
            validate_apertures(current, extra, name == "Exterior")
        stream = io.StringIO()
        writer = csv.DictWriter(stream, fieldnames=reader.fieldnames, delimiter="\t", lineterminator="\n")
        for row in extra:
            require(set(row) == set(reader.fieldnames), f"Schema mismatch in {name}")
            writer.writerow(row)
        result[name] = data + stream.getvalue().encode("ascii")
    return result


def validate_apertures(current, extra, street):
    # Compare each physical face with both existing panes and additions.
    def dimensions(row):
        point, normal, sizes = ("XYZ", ("NX", "NY"), "WH") if street else ("xyz", ("nx", "ny"), "wh")
        return (np.array([float(row[k]) for k in point]), np.array([float(row[k]) for k in normal]),
                np.array([float(row[k]) for k in sizes]))
    region = "world" if street else "cell"
    owners = "shell" if street else "ref"
    for i, addition in enumerate(extra):
        p, n, wh = dimensions(addition)
        for row in current + extra[:i]:
            if row[region] != addition[region]:
                continue
            if street and row[owners] != addition[owners]:
                continue
            q, m, other = dimensions(row)
            delta = q - p
            if abs(m @ n) < .99 or abs(delta[:2] @ n) > 5:
                continue
            span = abs(delta[:2] @ [-n[1], n[0]]), abs(delta[2])
            overlap = (wh + other) * .5 - span
            require(overlap.min() < .5, f"Overlapping panes {key(row)} and {key(addition)}")


def main():
    global F, rain, sun, ext
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True, help="Skyrim Data directory")
    parser.add_argument("--tables", type=Path, required=True, help="Original Windows NG tables")
    parser.add_argument("--out", type=Path, required=True, help="Parent directory for new Stock tables")
    parser.add_argument("--tools", type=Path, default=Path(__file__).parent)
    parser.add_argument("--embreex", type=Path)
    parser.add_argument("--pynifly", type=Path)
    args = parser.parse_args()
    sys.path[:0] = [str(p.resolve()) for p in (args.tools, args.embreex, args.pynifly) if p]
    import FindWindows as F
    import WindowShelter as rain
    import WindowSun as sun
    import WindowExterior as ext

    dest = (args.out / "Stock").resolve()
    require(dest != args.tables.resolve(), "Choose a separate output directory")
    dest.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as scratch:
        buildings = rain.Buildings(args.data.resolve(), Path(scratch))
        buildings.archive.roots.clear()  # Always sample the original stock BSA files.
        guardhouse(buildings.world, args.data)
        with np.errstate(invalid="ignore", divide="ignore"):
            rows = generate(buildings)
        files = merge(args.tables, rows)
        for name, data in files.items():
            (dest / (name+".tsv")).write_bytes(data)
    print("Added 34 two-sided windows and matching weather data.")


if __name__ == "__main__":
    main()

