# SPDX-License-Identifier: GPL-3.0-or-later
"""Measure the Blue Palace's central upper arch and two courtyard views.

Run beside FindWindows, WindowShelter and WindowSun. Arguments are Skyrim Data,
the base or merged runtime table directory and a separate output directory.
"""
import argparse
import csv
import io
from pathlib import Path
import tempfile

import numpy as np

from FindWindows import placed, rotation
import WindowShelter as weather
import WindowSun as sun

CELL = "00016A04"
ARCH = "0006CD36"
SIDE = ("0007FC02", "0006D745")
TARGETS = (ARCH, *SIDE)
TABLES = ("Windows.tsv", "Exterior.tsv", "Shelter.tsv", "Sun.tsv")


def key(row):
    return tuple(row[k] for k in weather.KEY)


def point(row, names="XYZ"):
    return np.array([float(row[k]) for k in names])


def measure(buildings, rows):
    world = buildings.world
    palace, entry = world.refs[0x801E3], world.refs[0x90E68]
    door, dest = world.refs[0x16B2A], world.refs[0x37F60]
    if (palace.base != 0x2E4D0 or entry.base != 0x90E67 or palace.modded or entry.modded
            or palace.world != 0x37EDF or entry.world != palace.world or dest.world != palace.world
            or door.cell != int(CELL, 16) or door.link != dest.fid or dest.link != door.fid):
        raise ValueError("Unexpected palace or entrance")
    for ref, row in rows.items():
        owner = world.refs[int(ref, 16)]
        if (owner.base != 0x6D728 or owner.cell != door.cell or owner.modded
                or row["base"] != "0006D728" or row["door"] != "00016B2A"
                or row["linked"] != "00037F60" or row["status"] != "outward"
                or row["material"] != "clear" or abs(float(row["w"])-60.) > .1
                or abs(float(row["h"])-140.) > .2):
            raise ValueError(f"Unexpected upper window {ref}")

    def glass(shell, location, axis):
        panes = buildings.glass(world.meshes[shell.base])
        found = [p for p in panes if np.linalg.norm(p.center-location) < .25
                 and abs(p.w-66.) < .1 and abs(p.h-148.) < .25 and p.normal[axis] < -.999]
        if len(found) != 1:
            raise ValueError(f"Courtyard glass changed at {location}")
        return next(placed(found, shell))

    def fit(ref, shell, center, normal, scale, projection):
        row = rows[ref]
        if normal[:2] @ point(row, ("NX", "NY")) < .99999:
            raise ValueError(f"Changed upper wall normal {ref}")
        # The physical opening and the near clipping plane serve separate
        # purposes. Keep weather samples on the actual facade.
        physical = dict(row, scale=f"{scale:.7f}")
        physical.update(zip("XYZ", (f"{v:.7f}" for v in center), strict=True))
        row["scale"] = physical["scale"]
        row.update(zip("XYZ", (f"{v:.7f}" for v in center+projection*normal), strict=True))
        buildings.fits[key(row)] = dict(exteriorRef=f"{shell.fid:08X}", exteriorDZ="",
                                        exteriorW="", exteriorH="")
        return physical

    # The entry has two exterior lights and an upper arch between them.
    # From the arch the central stone molding stands 25.73 units proud
    # and the lower lip extends 48. Include both for steep downward views.
    front = [glass(entry, [-152., y, 83.], 0) for y in (-152., 152.)]
    middle = (front[0].center+front[1].center)*.5
    n = front[0].normal
    if front[1].normal @ n < .9999 or np.linalg.norm(point(rows[ARCH], "xyz")-[-1152., -998.85, 717.07]) > .1:
        raise ValueError("Unexpected vestibule")
    tangent = np.array([n[1], -n[0], 0.])
    tri, _ = buildings.local(world.meshes[entry.base])
    vertices = tri.reshape(-1, 3) @ rotation(*entry.angles).T*entry.scale+entry.xyz
    local = (vertices-middle) @ np.stack([n, tangent, [0., 0., 1.]]).T
    lip = local[(np.abs(local) < [64., 65., 125.]).all(axis=1)]
    arch = lip[lip[:, 2] > -112.]
    if (not len(lip) or not len(arch) or abs(lip[:, 0].max()-48.) > .1
            or abs(arch[:, 0].max()-25.73) > .1):
        raise ValueError("Unexpected vestibule molding")
    # The renderer already clips 13 units in front of the arch.
    physical = [fit(ARCH, entry, middle, n, 912./576., 48.+2.-13.)]

    # Two rooms on the staggered side use one camera. The original wall
    # opened into the back of the roof. Use the first and third court
    # recesses in the matching upper course, preserving the interior pitch.
    sides = [glass(palace, [x, 600., -173.], 1) for x in (776., 168.)]
    separation = np.linalg.norm(sides[1].center-sides[0].center)
    delta = point(rows[SIDE[1]], "xyz")-point(rows[SIDE[0]], "xyz")
    if abs(separation-608.) > .1 or np.linalg.norm(delta-[0., -576., 0.]) > .1:
        raise ValueError("Unexpected side spacing")
    _, panes = buildings.local(world.meshes[palace.base])
    points = panes @ rotation(*palace.angles).T*palace.scale + palace.xyz
    for ref, pane in zip(SIDE, sides, strict=True):
        n = pane.normal
        local = (points-pane.center) @ np.stack([n, [n[1], -n[0], 0.], [0., 0., 1.]]).T
        rim = local[(np.abs(local) < [24., 45., 86.]).all(axis=1)]
        if not len(rim) or abs(rim[:, 0].max()-11.) > .1:
            raise ValueError(f"Unexpected court recess {ref}")
        # The room-only side windows have the default 6-unit clip depth.
        physical.append(fit(ref, palace, pane.center, n, separation/np.linalg.norm(delta), 11.+2.-6.))
    return physical


def generate(data, source, output):
    if output.resolve() == source.resolve():
        raise ValueError("Use a separate output directory")
    raw = {name: (source/name).read_bytes() for name in TABLES}
    tables = {}
    for name, content in raw.items():
        reader = csv.DictReader(io.StringIO(content.decode("utf-8-sig")), delimiter="\t")
        panes = [r for r in reader if r["cell"] == CELL and r["ref"] in TARGETS]
        table = {r["ref"]: r for r in panes}
        expected = set() if name == "Exterior.tsv" else set(TARGETS)
        if len(panes) != len(table) or set(table) != expected:
            raise ValueError(f"Unexpected upper palace windows in {name}")
        if name in ("Sun.tsv", "Shelter.tsv") and any(
                key(r) != key(tables["Windows.tsv"][ref]) for ref, r in table.items()):
            raise ValueError(f"Window keys disagree in {name}")
        tables[name] = table
    with tempfile.TemporaryDirectory() as scratch:
        buildings = weather.Buildings(data, Path(scratch))
        buildings.archive.roots = []
        apertures = measure(buildings, tables["Windows.tsv"])
        scene, meshes, origin = sun.geometry(buildings, apertures)
        roof = buildings.nearby(apertures)
        if not meshes or buildings.missing:
            raise ValueError(f"Incomplete palace geometry {buildings.missing}")
        lo, hi = roof.min(axis=1), roof.max(axis=1)
        for r in apertures:
            aperture = buildings.aperture(r)
            with np.errstate(invalid="ignore", divide="ignore"):
                cover = weather.measure(roof, lo, hi, aperture)
            mask = sun.visibility(scene, origin, aperture, r["material"])
            if len(mask) != len(sun.SKY) or int(mask, 16) < 0:
                raise ValueError("Invalid visibility mask")
            tables["Shelter.tsv"][r["ref"]].update(zip(weather.HEADER[len(weather.KEY):], cover, strict=True))
            tables["Sun.tsv"][r["ref"]]["visibility"] = mask
    output.mkdir(parents=True, exist_ok=True)
    for name, content in raw.items():
        lines = content.splitlines(keepends=True)
        fields = lines[0].decode("utf-8-sig").strip().split("\t")
        for i, line in enumerate(lines[1:], 1):
            if not line.startswith(b"00016A04\t"):
                continue
            body = line.rstrip(b"\r\n")
            old = dict(zip(fields, body.decode().split("\t"), strict=True))
            if old["ref"] in TARGETS:
                row = tables[name][old["ref"]]
                lines[i] = "\t".join(row[k] for k in fields).encode() + line[len(body):]
        (output/name).write_bytes(b"".join(lines))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    generate(args.data, args.source, args.output)

