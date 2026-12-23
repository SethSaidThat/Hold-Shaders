"""Measure street-facing glass for the live interior window table."""
import argparse
from collections import Counter
import csv
from functools import lru_cache
from pathlib import Path
import sys
import tempfile

import numpy as np

from FindWindows import placed, rotation
from WindowShelter import glass_position, Buildings, FACADES, GENERATED, KEY, SHOPS, ROOFS, facade_lights, read_table, trace
from WhiterunWindows import spans


HEADER = KEY + ("world shell base X Y Z NX NY W H bias style status "
                "shell_x shell_y shell_z shell_rx shell_ry shell_rz shell_scale "
                "u0 u1 reason").split()
MATCH = "cell ref X Y Z".split()
UP = np.array([0., 0., 1.])


def tangent(n):
    # Screen right for a viewer on the street looking inward.
    return np.array([-n[1], n[0], 0.])


def key(row):
    return tuple(row[k] for k in MATCH)


def anchors(folder):
    result = {key(r): r for r in read_table(folder/"Discovery.tsv") if r["status"] == "candidate"}
    if (folder/"Additional.tsv").exists():
        result.update((key(r), r) for r in read_table(folder/"Additional.tsv") if r["status"] == "candidate")
    return result


def group(row, pieces, shell):
    """Select real glass using shell-local positions, without render offsets."""
    cell, ref = (int(row[k], 16) for k in ("cell", "ref"))
    outward = np.array([float(row["NX"]), float(row["NY"]), 0.])
    upper = (cell in SHOPS or cell in FACADES) and int(row["base"], 16) in ROOFS
    if cell in FACADES:
        result = facade_lights(row, pieces, shell)
        outward = spans(result)[1]
    elif cell in SHOPS:
        # The short arched trim is a separate forward-facing face. Only the
        # recessed, full-height pane should be replaced on the lower floor.
        xy = SHOPS[cell].openings[ref]
        if upper:
            local = [p for p in pieces if np.max(abs(p.center[:2]-xy)) < 51 and
                     p.center[2] > 250 and 29 < p.h < 31]
        else:
            local = [p for p in pieces if np.max(abs(p.center[:2]-xy)) < 24 and 130 < p.h < 160]
        result = list(placed(local, shell))
    else:
        # Riften has two parallel layers about one unit apart. The glass must
        # cover the forward glow layer, not only the buried diffuse texture.
        anchor = glass_position(row)
        local = (anchor-shell.xyz) @ rotation(*shell.angles) / shell.scale
        close = [p for p in pieces if np.linalg.norm(p.center-local) < 2.5]
        faces = [p for p in placed(close, shell) if p.normal @ outward > .999]
        result = [max(faces, key=lambda p: p.center @ outward)] if faces else []
    if len(result) != (3 if upper else 1) or any(p.normal @ outward < .999 for p in result):
        raise ValueError(f"Unexpected exterior geometry for {row['editor']} {row['ref']}")
    # Snap sub-degree face noise to the measured wall axis. Preserve stile gaps
    # when mapping three separate lights to one continuous interior opening.
    n = outward / np.linalg.norm(outward)
    positions = np.array([p.center @ tangent(n) for p in result])
    widths = np.array([p.w for p in result])
    left, right = positions-widths*.5, positions+widths*.5
    start, end = left.min(), right.max()
    for index in np.argsort(positions):
        yield result[index], n, (left[index]-start)/(end-start), (right[index]-start)/(end-start)


def dimensions(pane, style, peak):
    # Insets are per edge. The shader preserves the pointed crown and the
    # shallow arch in the main Whiterun windows.
    if style == "diamond":
        inset_x, inset_z = (.55, .90) if peak else (1.20, .55)
        if not peak and pane.h < 60:
            # The Huntsman's continuous transom has a sloped lower edge
            # and the left stile encroaches at its bottom corner.
            inset_x, inset_z = 1.75, 1.20
    elif style == "clear":
        inset_x = inset_z = 1.65
    elif style == "sash":
        # The sash mask contains its own outer border and painted bars.
        inset_x = inset_z = 0.
    else:
        raise ValueError(f"Unknown style {style}")
    return pane.w-2*inset_x, pane.h-2*inset_z


def street_access(local, p, n, w, h, bias):
    """Check the exterior shell only, leaving real neighboring buildings intact."""
    # Sample the visible surface from below and head-on. This catches the
    # farmhouse roofs that are modeled in front of glazed sections.
    axes = np.stack((n, tangent(n), UP))
    triangles = (local-p) @ axes.T
    lo, hi = triangles.min(axis=1), triangles.max(axis=1)
    use = np.all((hi >= [bias, -w/2-40, -h/2-66]) &
                 (lo <= [96, w/2+40, h/2+8]), axis=1)
    t = triangles[use]
    if not len(t):
        return "open"
    rays = np.array([[1., y, z] for y in (-.35, 0., .35) for z in (-.60, -.2, 0.)])
    points = np.array([[bias, x*w, z*h] for x in (-.32, 0., .32) for z in (-.3, 0., .3)])
    directions = np.tile(rays, (len(points), 1))
    distance = trace(t, np.repeat(points, len(rays), axis=0), directions)
    best = (distance > 94.).reshape(len(points), len(rays)).sum(axis=0).max()
    if best == 0:
        return "blocked"
    return "partial" if best < 6 else "open"


def measure(buildings, rows, discovered):
    world = buildings.world

    @lru_cache(maxsize=8)
    def structure(fid):
        ref = world.refs[fid]
        local, _ = buildings.local(world.meshes[ref.base])
        return local @ rotation(*ref.angles).T*ref.scale + ref.xyz

    for row in rows:
        if row["status"] == "outward":
            continue
        cell = int(row["cell"], 16)
        if cell in FACADES:
            fid = FACADES[cell].shell
        elif cell in SHOPS:
            fid = SHOPS[cell].shell
        else:
            fid = int(discovered[key(row)]["exteriorRef"], 16)
        shell = world.refs[fid]
        entrance = world.refs[int(row["linked"], 16)]
        if not shell.world or shell.world != entrance.world:
            raise ValueError(f"Exterior world mismatch at {row['ref']}")
        parts = buildings.glass(world.meshes[shell.base])
        for pane, normal, u0, u1 in group(row, parts, shell):
            style = row["material"]
            width, height = dimensions(pane, style, u1-u0 < .5)
            fit = discovered.get(key(row), {}) if cell not in SHOPS and cell not in FACADES else {}
            width = float(fit.get("exteriorW") or width)
            height = float(fit.get("exteriorH") or height)
            dz = float(fit.get("exteriorDZ") or 0.)
            bias = float(fit.get("exteriorBias") or .90)
            if not (2 < width <= pane.w+.01 and 2 < height <= pane.h+.01
                    and height+abs(dz)*2 <= pane.h+.05 and 0 <= bias <= 6):
                raise ValueError(f"Invalid exterior fit at {row['editor']} {row['ref']}")
            center = pane.center+UP*dz
            reason = street_access(structure(fid), center, normal, width, height, bias)
            status = "skip" if reason == "blocked" else "candidate"
            yield [*(row[k] for k in KEY), f"{shell.world:08X}", f"{fid:08X}", f"{shell.base:08X}",
                   *(f"{v:.7f}" for v in (*center, *normal[:2], width, height, bias)),
                   style, status,
                   *(f"{v:.9f}" for v in (*shell.xyz, *shell.angles, shell.scale)),
                   f"{u0:.7f}", f"{u1:.7f}", reason]


def generate(args):
    rows = read_table(args.folder/"Windows.tsv")
    discovered = anchors(args.folder)
    with tempfile.TemporaryDirectory() as tmp:
        buildings = Buildings(args.data, Path(tmp))
        result = list(measure(buildings, rows, discovered))
    if not result or any(len(row) != len(HEADER) for row in result):
        raise ValueError("Missing exterior rows or invalid columns")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with args.out.open("w", encoding="ascii", newline="") as stream:
        writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
        writer.writerow(HEADER)
        writer.writerows(result)
    print(len(rows), "interior keys,", len(result), "exterior surfaces", Counter(r[-1] for r in result))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True)
    parser.add_argument("--pynifly", type=Path, help="Folder containing pyn/pynifly.py")
    parser.add_argument("--folder", type=Path, default=GENERATED)
    parser.add_argument("--out", type=Path, default=GENERATED/"Exterior.tsv")
    args = parser.parse_args()
    if args.pynifly:
        sys.path.insert(0, str(args.pynifly.resolve()))
    generate(args)
