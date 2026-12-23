"""Measure the six upper windows of Belethor's General Goods from stock Skyrim.

Use Python 3.10+, NumPy, lz4, embreex, PyNifly and the accompanying window
tools. Give --tables the directory with the four prior TSVs and --out a
separate directory. PyNifly reads temporary geometry during the weather
survey. Only placement and exposure data are kept in the output.
"""
import argparse
import csv
import sys
import tempfile
from pathlib import Path

import numpy as np

CELL = "000165B3"
SHELL = "0001BF79"
FRONT = ("0005D612", "0005D60D", "0005D60C", "0005D60B")
ENDS = ("0005D20D", "0005D217")
BIAS = 1.1


def require(ok, why):
    if not ok:
        raise ValueError(why)


def check(a, b, label, tolerance=.002):
    require(np.allclose(a, b, atol=tolerance, rtol=0), f"{label}: got {a}, expected {b}")


def numbers(row, fields):
    return [float(row[k]) for k in fields.split()]


def set_fields(row, fields, values):
    row.update(zip(fields.split(), (f"{v:.7f}" for v in values), strict=True))


def select(rows, ref):
    return [r for r in rows if r["cell"] == CELL and r["ref"] == ref]


def measure(buildings, tables):
    import FindWindows as survey
    import WhiterunWindows as shop
    import WindowExterior as street
    import WindowShelter as rain
    import WindowSun as sun

    world = buildings.world
    shell, door, link = (world.refs[i] for i in (0x1BF79, 0x16607, 0x1A6F5))
    require(shell.base == 0x1BF78 and shell.world == link.world == 0x1A26F
            and door.link == link.fid and link.link == door.fid, "Unexpected shop entrance or shell")
    turn = survey.rotation(0, 0, survey.bearing(door, link)[0])
    transform = survey.rotation(*shell.angles)
    pose = (*shell.xyz, *shell.angles, shell.scale)
    shell_fields = "shell_x shell_y shell_z shell_rx shell_ry shell_rz shell_scale"

    def glass(base):
        raw = buildings.archive.load(world.meshes[base])
        return [p for is_glass, pts, faces in shop.shapes(raw) if is_glass
                for p in survey.planar_panels(pts, faces, "wrwindows01.dds")]

    exterior = glass(shell.base)
    # The end gables each have one painted transom, separate from the
    # twelve individually modeled lights over the entrance and porch.
    sides = list(survey.placed([p for p in exterior if 96 < p.w < 98 and 50 < p.h < 51], shell))
    require(len(sides) == 2, "Expected two painted end windows")
    triangles = buildings.local(world.meshes[shell.base])[0] @ transform.T * shell.scale + shell.xyz
    bank = [r for r in tables["Windows"] if r["cell"] == CELL]
    apertures = {}
    for ref in FRONT + ENDS:
        room, = select(bank, ref)
        wall = world.refs[int(ref, 16)]
        is_side = ref in ENDS
        require(wall.cell == door.cell == int(CELL, 16)
                and wall.base == int(room["base"], 16) == (0x5D1D1 if is_side else 0x5D610)
                and room["door"] == "00016607" and room["linked"] == "0001A6F5"
                and room["material"] == "diamond", f"Unexpected room {ref}")
        check(numbers(room, "ref_x ref_y ref_z ref_rx ref_ry ref_rz ref_scale"),
              (*wall.xyz, *wall.angles, wall.scale), ref)
        pane, = survey.placed(glass(wall.base), wall)
        normal = -pane.normal
        check(numbers(room, "nx ny w h"), (*normal[:2], pane.w, pane.h), ref)
        surfaces = select(tables["Exterior"], ref)
        old_key = [room[k] for k in rain.KEY]
        if not is_side:
            check(numbers(room, "x y z"), pane.center-.9*normal, ref)
            point, face, width, height, owner = buildings.aperture(room)
            check(numbers(room, "X Y Z NX NY"), (*point, *face[:2]), ref)
            check(face, turn @ normal, ref)
            require(owner == SHELL and len(surfaces) == 3, f"Expected three lights for {ref}")
            for entry, (light, n, u0, u1) in zip(surfaces, street.group(room, exterior, shell), strict=True):
                w, h = street.dimensions(light, "diamond", True)
                check(numbers(entry, "X Y Z NX NY W H bias u0 u1"),
                      (*light.center, *n[:2], w, h, .9, u0, u1), ref)
                check(numbers(entry, shell_fields), pose, ref)
                require([entry[k] for k in rain.KEY] == old_key and entry["shell"] == SHELL
                        and entry["base"] == "0001BF78" and entry["status"] == "candidate"
                        and street.street_access(triangles, light.center, n, w, h, .9) == entry["reason"] == "open",
                        f"Changed street placement for {ref}")
            print(f"{ref} verified one room transom and three street openings")
            continue

        # Pair by the direction through the door. The old estimates on
        # solid wall lie off center horizontally and below the actual glass.
        target, = [q for q in sides if q.normal @ (turn @ normal) > .999]
        sides = [q for q in sides if q is not target]
        point, face = target.center, target.normal
        check([pane.w, pane.h, target.w, target.h], [136, 53, 96.98, 50.12], ref)
        check(numbers(room, "x y z"), pane.center-normal*(.9 if room["status"] == "outward" else BIAS), ref)
        set_fields(room, "x y z nx ny w h", (*(pane.center-BIAS*normal), *normal[:2], pane.w, pane.h))
        set_fields(room, "X Y Z NX NY scale", (*point, *face[:2], target.h/pane.h))
        room["status"] = "candidate"
        access = street.street_access(triangles, point, face, target.w, target.h, BIAS)
        require(access == "open", f"{ref} street approach is {access}")
        key = {k: room[k] for k in rain.KEY}
        require(len(surfaces) <= 1, f"Duplicate street records for {ref}")
        entry = surfaces[0] if surfaces else {}
        entry.update(key, world=f"{shell.world:08X}", shell=SHELL, base=f"{shell.base:08X}",
                     style="diamond", status="candidate", reason=access)
        set_fields(entry, "X Y Z NX NY W H bias u0 u1",
                   (*point, *face[:2], target.w, target.h, BIAS, 0, 1))
        entry.update(zip(shell_fields.split(), (f"{v:.9f}" for v in pose), strict=True))
        if not surfaces:
            tables["Exterior"].append(entry)
        for name in ("Shelter", "Sun"):
            row, = select(tables[name], ref)
            require([row[k] for k in rain.KEY] == old_key, f"Wrong {name} key for {ref}")
            row.update(key)
        apertures[ref] = (point, face, target.w, target.h, SHELL)
        buildings.fits[tuple(key.values())] = dict(exteriorRef=SHELL, exteriorW=target.w,
                                                   exteriorH=target.h, exteriorDZ=0.)

    # Include the entire building when choosing nearby architecture. The
    # original weather maps for the twelve front lights remain unchanged.
    nearby = buildings.nearby(bank)
    lo, hi = nearby.min(axis=1), nearby.max(axis=1)
    scene, meshes, origin = sun.geometry(buildings, bank)
    require(not buildings.missing, f"Missing architecture: {buildings.missing}")
    for ref, aperture in apertures.items():
        row, = select(tables["Shelter"], ref)
        weather = rain.measure(nearby, lo, hi, aperture)
        row.update(zip(rain.HEADER[len(rain.KEY):], weather, strict=True))
        mask, = select(tables["Sun"], ref)
        mask["visibility"] = sun.visibility(scene, origin, aperture, "diamond")
        require(len(mask["visibility"]) == len(sun.SKY), f"Missing sun samples for {ref}")
        print(f"{ref} street open, center {aperture[0].round(3)}, exposure {weather}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True, help="Stock Skyrim Special Edition Data folder")
    parser.add_argument("--tables", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--tools", type=Path, default=Path(__file__).parent)
    parser.add_argument("--pynifly", type=Path, help="Directory containing the pyn package")
    parser.add_argument("--embreex", type=Path, help="Optional embreex import directory")
    args = parser.parse_args()
    if args.out.resolve() == args.tables.resolve():
        parser.error("Use a separate output directory.")
    sys.path[:0] = [str(p.resolve()) for p in (args.tools, args.pynifly, args.embreex) if p]
    import WindowShelter as rain

    tables = {k: rain.read_table(args.tables/(k+".tsv")) for k in ("Windows", "Exterior", "Shelter", "Sun")}
    with tempfile.TemporaryDirectory() as tmp:
        measure(rain.Buildings(args.data, Path(tmp)), tables)
    args.out.mkdir(exist_ok=True, parents=True)
    for name, rows in tables.items():
        with (args.out/(name+".tsv")).open("w", encoding="ascii", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=rows[0].keys(), delimiter="\t", lineterminator="\n")
            writer.writeheader()
            writer.writerows(rows)
        print(name, len(rows))


if __name__ == "__main__":
    main()
