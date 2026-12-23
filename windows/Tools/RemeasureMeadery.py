# SPDX-License-Identifier: GPL-3.0-or-later
"""Rebuild Black-Briar Meadery's two western window groups.

Place beside FindWindows.py, WindowExterior.py, WindowShelter.py and WindowSun.py.
Provide Skyrim's Data directory, the base or combined table folder and a separate
output folder. Uses the original mesh archives, NumPy, PyNifly, embreex and lz4.
"""
import argparse
import csv
import io
from pathlib import Path
import tempfile

import numpy as np

import FindWindows
import WindowExterior as exterior
import WindowShelter as weather
import WindowSun as sun

CELL = "00016BDC"
DOCK = "0004228B"
# Each long wall has four sections. The last two used the same opening in
# separate worldspaces. Measure the unused section one module farther west.
NEIGHBOR = {"0009F6CE": "0009F6CD", "0009F6D0": "0009F6CF"}
TABLES = ("Windows.tsv", "Exterior.tsv", "Sun.tsv", "Shelter.tsv")
SHELLS = {
    0x3C: (0x94FCE, 0xF03DE),
    0x16BB4: (0x8C019, 0xF03D6),
}


def identity(row):
    return tuple(row[k] for k in weather.KEY)


def point(row, axes="XYZ"):
    return np.array([float(row[k]) for k in axes])


def read(raw):
    lines = csv.DictReader(io.StringIO(raw.decode("utf-8-sig")), delimiter="\t")
    panes = [row for row in lines if row["cell"] == CELL]
    table = {identity(row): row for row in panes}
    if len(panes) != 40 or len(table) != 40:
        raise ValueError("Expected 40 unique panes for Black-Briar Meadery")
    return table


def measure(buildings, windows, street):
    world = buildings.world
    shells = {}
    for space, ids in SHELLS.items():
        for fid in ids:
            ref = world.refs[fid]
            if ref.world != space or ref.initially_disabled:
                raise ValueError(f"Unexpected meadery shell {fid:08X}")
            local = buildings.glass(world.meshes[ref.base])
            shells[fid] = list(FindWindows.placed(local, ref))

    updates = [r for r in windows.values() if r["ref"] in NEIGHBOR]
    if len(updates) != 8:
        raise ValueError("Expected eight dock panes")
    for row in updates:
        old = street[identity(row)]
        if (row["linked"] != DOCK or row["door"] != "0004228C" or row["base"] != "00096F9E"
                or old["shell"] != "000F03DE" or old["world"] != "0000003C"):
            raise ValueError("Incorrect dock connection")
        adjacent = [v for v in windows.values() if v["ref"] == NEIGHBOR[row["ref"]]]
        step = np.array([256., 0., 0.])
        peer = min(adjacent, key=lambda v: np.linalg.norm(point(v, "xyz")-point(row, "xyz")-step))
        if np.linalg.norm(point(peer, "xyz")-point(row, "xyz")-step) > .01:
            raise ValueError("Interior wall module changed")
        target = point(peer)-step
        if min(np.linalg.norm(point(row)-p) for p in (point(peer), target)) > .02:
            raise ValueError("Unexpected starting projection")
        matches = [p for p in shells[0xF03DE] if np.linalg.norm(p.center-target) < .02]
        if len(matches) != 1:
            raise ValueError("Expected one recessed glass face")
        pane = matches[0]
        row.update(zip(("X", "Y", "Z", "NX", "NY"),
                       (f"{v:.5f}" for v in (*pane.center, *pane.normal[:2])), strict=True))

    # The scene may already be looking through either door. Confirm that
    # both sets of exterior models have matching glass at every destination.
    for space, (east, long_wall) in SHELLS.items():
        taken = set()
        for row in windows.values():
            fid = east if row["ref"] in ("0009F69E", "0009F69F") else long_wall
            matches = [i for i, p in enumerate(shells[fid])
                       if np.linalg.norm(p.center-point(row)) < .02
                       and p.normal[:2] @ point(row, ("NX", "NY")) > .999]
            if len(matches) != 1 or (fid, matches[0]) in taken:
                raise ValueError(f"Unmatched or repeated pane {row['ref']} in {space:08X}")
            taken.add((fid, matches[0]))
        print(f"{space:08X} verified {len(taken)} unique destinations")

    # The street surface covers the second layer of the Riften mesh.
    anchors = {exterior.key(r): {"exteriorRef": "000F03DE"} for r in updates}
    generated = list(exterior.measure(buildings, updates, anchors))
    if len(generated) != 8:
        raise ValueError("Incomplete street map")
    for result in generated:
        row = dict(zip(exterior.HEADER, result, strict=True))
        if row["status"] != "candidate" or row["reason"] != "open":
            raise ValueError(f"Street face obscured at {row['ref']}")
        street[identity(row)].update(row)
    return updates


def bake(buildings, updates, sunlight, shelter):
    scene, meshes, origin = sun.geometry(buildings, updates)
    triangles = buildings.nearby(updates)
    if not meshes or buildings.missing:
        raise ValueError(f"Incomplete meadery geometry {buildings.missing}")
    lo, hi = triangles.min(axis=1), triangles.max(axis=1)
    for row in updates:
        key = identity(row)
        aperture = buildings.aperture(row)
        with np.errstate(invalid="ignore", divide="ignore"):
            cover = weather.measure(triangles, lo, hi, aperture)
        mask = sun.visibility(scene, origin, aperture, row["material"])
        if len(mask) != len(sun.SKY) or int(mask, 16) < 0:
            raise ValueError("Invalid sky data")
        shelter[key].update(zip(weather.HEADER[len(weather.KEY):], cover, strict=True))
        sunlight[key]["visibility"] = mask


def generate(data, source, output):
    if source.resolve() == output.resolve():
        raise ValueError("Use a separate output directory")
    files = {name: (source/name).read_bytes() for name in TABLES}
    maps = {name: read(raw) for name, raw in files.items()}
    if any(m.keys() != maps["Windows.tsv"].keys() for m in maps.values()):
        raise ValueError("Window keys disagree between tables")
    with tempfile.TemporaryDirectory() as scratch:
        buildings = weather.Buildings(data, Path(scratch))
        buildings.archive.roots = []
        updates = measure(buildings, maps["Windows.tsv"], maps["Exterior.tsv"])
        bake(buildings, updates, maps["Sun.tsv"], maps["Shelter.tsv"])
    output.mkdir(parents=True, exist_ok=True)
    for name, raw in files.items():
        lines = raw.splitlines(keepends=True)
        columns = lines[0].decode("utf-8-sig").strip().split("\t")
        for i, line in enumerate(lines[1:], 1):
            if not line.startswith(b"00016BDC\t"):
                continue
            body = line.rstrip(b"\r\n")
            old = dict(zip(columns, body.decode().split("\t"), strict=True))
            if old["ref"] in NEIGHBOR:
                row = maps[name][identity(old)]
                lines[i] = "\t".join(row[k] for k in columns).encode() + line[len(body):]
        (output/name).write_bytes(b"".join(lines))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    generate(args.data, args.source, args.output)

