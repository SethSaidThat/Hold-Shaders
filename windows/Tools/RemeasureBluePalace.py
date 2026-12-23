# SPDX-License-Identifier: GPL-3.0-or-later
"""Rebuild the room-side projection of the Blue Palace's lower courtyard window.

Run beside FindWindows, WindowShelter and WindowSun using Skyrim's original
Data directory, a source table folder and a separate output folder.
"""
import argparse
import csv
import io
from pathlib import Path
import tempfile

import numpy as np
from embreex.mesh_construction import TriangleMesh
from embreex.rtcore_scene import EmbreeScene

from FindWindows import rotation
import WindowShelter as weather
import WindowSun as sun

CELL, TARGET, PEER = "00016A04", "0006CD25", "0006CE0B"
SHELL = "000801E3"
TABLES = ("Windows.tsv", "Exterior.tsv", "Shelter.tsv", "Sun.tsv")


def key(row):
    return tuple(row[k] for k in weather.KEY)


def point(row, keys="XYZ"):
    return np.array([float(row[k]) for k in keys])


def measure(buildings, rows):
    world = buildings.world
    shell = world.refs[int(SHELL, 16)]
    door, destination = world.refs[0x16B2A], world.refs[0x37F60]
    if (shell.base != 0x2E4D0 or shell.modded or shell.world != 0x37EDF
            or destination.world != shell.world or door.cell != int(CELL, 16)
            or door.link != destination.fid or destination.link != door.fid):
        raise ValueError("Unexpected Blue Palace courtyard")
    groups = {}
    for name in (TARGET, PEER):
        ref = world.refs[int(name, 16)]
        panes = [r for r in rows if r["ref"] == name]
        if ref.cell != door.cell or ref.base != 0x6ABB2 or ref.modded or len(panes) != 32:
            raise ValueError(f"Unexpected palace sash {name}")
        if any(r["status"] != "outward" or r["base"] != "0006ABB2" or r["door"] != "00016B2A"
               or r["linked"] != "00037F60" or r["material"] != "clear"
               or abs(float(r["scale"])-1.) > 1e-5 for r in panes):
            raise ValueError(f"Unexpected palace projection {name}")
        groups[name] = sorted(panes, key=lambda r: (round(float(r["x"]), 2), float(r["z"])))
    target_panes, peer_panes = groups[TARGET], groups[PEER]
    n = rotation(*shell.angles) @ np.array([-1., 0., 0.])
    lateral = np.array([n[1], -n[0], 0.])
    if any(point(r, ("NX", "NY")) @ n[:2] < .99999 for r in target_panes+peer_panes):
        raise ValueError("Wrong courtyard normal")
    # The room has staggered bays. The outside model has a single flat
    # courtyard wall at this height. Keep the measured left/right spacing
    # and height, but put this sash at its sibling's depth.
    for r, peer in zip(target_panes, peer_panes, strict=True):
        if np.linalg.norm(point(r, "xyz")-point(peer, "xyz")-[864., 608., 0.]) > .01:
            raise ValueError("Palace window grid changed")
        target = point(peer)-864.*lateral
        diff = target-point(r)
        if abs(diff @ lateral) > .01 or abs(diff[2]) > .01 or not -.01 <= diff @ n <= 980.:
            raise ValueError("Unexpected court projection")
        r.update(zip(("X", "Y"), (f"{v:.7f}" for v in target[:2]), strict=True))

    # Check the masonry at each pane center and all four corners. The stone
    # plinth above the window is set eight units back from the lower wall.
    triangles, _ = buildings.local(world.meshes[shell.base])
    origin = shell.xyz
    scene = EmbreeScene()
    vertices = triangles @ rotation(*shell.angles).T * shell.scale
    mesh = TriangleMesh(scene, np.ascontiguousarray(vertices, dtype=np.float32))
    up = np.array([0., 0., 1.])
    samples = np.array([point(r)-origin + x*float(r["w"])*lateral + z*float(r["h"])*up
                        for r in target_panes+peer_panes
                        for x, z in ((0.,0.),(-.5,-.5),(-.5,.5),(.5,-.5),(.5,.5))])

    def hit(starts, direction):
        return scene.run(starts.astype(np.float32), np.tile(direction, (len(starts), 1)).astype(np.float32),
                         query="DISTANCE")

    rear = hit(samples, -n)
    front = hit(samples, n)
    floor = hit(samples+6.*n, -up)
    if (rear.min() < 1.9 or rear.max() > 10.1 or np.max(np.abs(rear[:160]-rear[160:])) > .1
            or front.min() < 120. or not np.all(np.abs(samples[:, 2]-floor+608.) < .1)):
        raise ValueError("Courtyard wall, window clearance or floor changed")
    print(f"{len(samples)} points on both sashes. Wall {rear.min():.2f} to {rear.max():.2f}, "
          f"floor clearance {floor.min():.2f} to {floor.max():.2f}.")
    return target_panes


def generate(data, source, output):
    if output.resolve() == source.resolve():
        raise ValueError("Use a separate output directory")
    raw = {name: (source/name).read_bytes() for name in TABLES}
    tables = {}
    for name, content in raw.items():
        reader = csv.DictReader(io.StringIO(content.decode("utf-8-sig")), delimiter="\t")
        panes = [r for r in reader if r["cell"] == CELL and r["ref"] in (TARGET, PEER)]
        table = {key(r): r for r in panes}
        if len(panes) != (0 if name == "Exterior.tsv" else 64) or len(panes) != len(table):
            raise ValueError(f"Unexpected sash count in {name}")
        if name in ("Sun.tsv", "Shelter.tsv") and table.keys() != tables["Windows.tsv"].keys():
            raise ValueError(f"Window keys disagree in {name}")
        tables[name] = table
    with tempfile.TemporaryDirectory() as scratch:
        buildings = weather.Buildings(data, Path(scratch))
        buildings.archive.roots = []
        updates = measure(buildings, tables["Windows.tsv"].values())
        buildings.fits.update({key(r): dict(exteriorRef=SHELL, exteriorDZ="", exteriorW="", exteriorH="")
                               for r in updates})
        scene, meshes, origin = sun.geometry(buildings, updates)
        roof = buildings.nearby(updates)
        if not meshes or buildings.missing:
            raise ValueError(f"Incomplete courtyard geometry {buildings.missing}")
        lo, hi = roof.min(axis=1), roof.max(axis=1)
        for r in updates:
            aperture = buildings.aperture(r)
            with np.errstate(invalid="ignore", divide="ignore"):
                cover = weather.measure(roof, lo, hi, aperture)
            mask = sun.visibility(scene, origin, aperture, r["material"])
            if len(mask) != len(sun.SKY) or int(mask, 16) < 0:
                raise ValueError("Invalid visibility mask")
            tables["Shelter.tsv"][key(r)].update(zip(weather.HEADER[len(weather.KEY):], cover, strict=True))
            tables["Sun.tsv"][key(r)]["visibility"] = mask
    output.mkdir(parents=True, exist_ok=True)
    for name, content in raw.items():
        lines = content.splitlines(keepends=True)
        fields = lines[0].decode("utf-8-sig").strip().split("\t")
        for i, line in enumerate(lines[1:], 1):
            if not line.startswith(b"00016A04\t"):
                continue
            body = line.rstrip(b"\r\n")
            old = dict(zip(fields, body.decode().split("\t"), strict=True))
            if old["ref"] == TARGET:
                r = tables[name][key(old)]
                lines[i] = "\t".join(r[k] for k in fields).encode() + line[len(body):]
        (output/name).write_bytes(b"".join(lines))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    generate(args.data, args.source, args.output)

