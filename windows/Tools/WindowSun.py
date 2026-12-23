"""Bake the visible fraction of each exterior window over the front half of the sky."""
import argparse
from collections import defaultdict
import csv
import gc
from pathlib import Path
import sys
import tempfile

import numpy as np
from embreex.mesh_construction import TriangleMesh
from embreex.rtcore_scene import EmbreeScene

from WindowShelter import Buildings, GENERATED, KEY, read_table, rotation


AZIMUTH = np.linspace(-90., 90., 17)
ALTITUDE = np.linspace(0., 90., 13)
RANGE = 3072.
MARGIN = 1900.
UP = np.array([0., 0., 1.])


def sky():
    """Row-major, starting on the horizon at the negative tangent."""
    a, b = np.meshgrid(np.deg2rad(AZIMUTH), np.deg2rad(ALTITUDE))
    vectors = np.stack((np.cos(a)*np.cos(b), np.sin(a)*np.cos(b), np.sin(b)), axis=-1)
    vectors[abs(vectors) < 1.e-10] = 0
    return vectors.reshape(-1, 3)


SKY = sky()


def geometry(buildings, rows):
    # Include vertical walls as well as porch roofs. Nearby buildings in other
    # exterior cells can cast long shadows, but must belong to the same world.
    world = buildings.world.refs[int(rows[0]["linked"], 16)].world
    points = np.array([[float(row[k]) for k in "XYZ"] for row in rows])
    origin = points.mean(axis=0)
    lo = points.min(axis=0) - [RANGE+128, RANGE+128, 128]
    hi = points.max(axis=0) + RANGE + 128
    origins = buildings.origins[world]
    selected = np.all((origins >= lo-MARGIN) & (origins <= hi+MARGIN), axis=1)
    buildings.include_owners(world, rows, selected)
    scene = EmbreeScene()
    meshes = []
    for index in np.flatnonzero(selected):
        ref = buildings.placed[world][index]
        name = buildings.world.meshes[ref.base]
        local, _ = buildings.local(name)
        if not len(local):
            continue
        triangles = local @ rotation(*ref.angles).T * ref.scale + ref.xyz
        inside = np.all((triangles.max(axis=1) >= lo) & (triangles.min(axis=1) <= hi), axis=1)
        if inside.any():
            # Rebase in double precision before handing vertices to Embree.
            points = np.ascontiguousarray(triangles[inside]-origin, dtype=np.float32)
            meshes.append(TriangleMesh(scene, points))
    if not meshes:
        raise ValueError(f"No exterior architecture found for {rows[0]['editor']}")
    return scene, meshes, origin


def sample_points(style):
    if style == "sash":
        # The three columns and two rows on the farmhouse atlas have painted bars.
        horizontal = [-.375, -.25, -.065, .065, .25, .375]
        vertical = [-.38, -.23, -.095, .095, .23, .38]
    else:
        horizontal = np.linspace(-.36, .36, 5)
        vertical = np.linspace(-.41, .41, 6)
    return np.array([(x, y) for x in horizontal for y in vertical])


def visibility(scene, origin, aperture, style):
    point, normal, width, height, _ = aperture
    tangent = np.array([-normal[1], normal[0], 0.])
    dirs = SKY @ np.stack([normal, tangent, UP])
    samples = sample_points(style) @ np.stack([width*tangent, height*UP])
    starts = point-origin + normal*6 + samples
    rays = np.repeat(starts, len(SKY), axis=0).astype(np.float32)
    directions = np.tile(dirs, (len(starts), 1)).astype(np.float32)
    distances = scene.run(rays, directions, query="DISTANCE")
    fractions = (distances.reshape(len(starts), -1) > RANGE).mean(axis=0)
    return "".join(f"{digit:X}" for digit in np.floor(15*fractions+.5).astype(int))


def bake(data, windows, output):
    panes = read_table(windows)
    groups = defaultdict(list)
    for row in panes:
        groups[row["cell"], row["linked"]].append(row)
    if not panes:
        raise ValueError("The live window table is empty")
    values = {}
    with tempfile.TemporaryDirectory() as scratch:
        buildings = Buildings(data, Path(scratch))
        buildings.load_fits(windows.parent)
        for i, rows in enumerate(groups.values(), 1):
            scene, meshes, origin = geometry(buildings, rows)
            for row in rows:
                key = tuple(row[k] for k in KEY)
                if key in values:
                    raise ValueError(f"Duplicate live pane {key}")
                mask = visibility(scene, origin, buildings.aperture(row), row["material"])
                if len(mask) != len(SKY):
                    raise ValueError(f"Invalid visibility data for {key}")
                values[key] = mask
                if row["status"] == "verified":
                    print(row["ref"], "normal incidence:", mask[8::len(AZIMUTH)], flush=True)
            del meshes, scene
            if i % 8 == 0:
                gc.collect()
                print(f"{i} entrances, {len(values)} panes", flush=True)
        if buildings.missing:
            raise ValueError(f"Missing meshes: {sorted(buildings.missing)}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", encoding="ascii", newline="") as stream:
        writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
        writer.writerow([*KEY, "visibility"])
        for row in panes:
            key = tuple(row[k] for k in KEY)
            writer.writerow([*key, values[key]])
    print(f"Wrote {len(values)} panes to {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True)
    parser.add_argument("--pynifly", type=Path, help="Directory containing pyn/pynifly.py")
    parser.add_argument("--windows", type=Path, default=GENERATED/"Windows.tsv")
    parser.add_argument("--out", type=Path, default=GENERATED/"Sun.tsv")
    args = parser.parse_args()
    if args.pynifly:
        sys.path.insert(0, str(args.pynifly.resolve()))
    bake(args.data, args.windows, args.out)
