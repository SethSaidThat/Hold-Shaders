"""Measure weather exposure at the physical exterior glass of the live windows."""
import argparse
from collections import Counter, defaultdict
import csv
from dataclasses import replace
from functools import lru_cache
import gc
from pathlib import Path
import re
import sys
import tempfile

import numpy as np

from FindWindows import Map, Meshes, inspect, placed, rotation
from WhiterunWindows import BUILDINGS, FACADES, ROOFS, center, physical_lights, spans


GENERATED = Path(__file__).resolve().parents[1] / "Generated"
SHOPS = {building.cell: building for building in BUILDINGS}
KEY = "cell ref x y z".split()
HEADER = KEY + "rain snow cover reach height clear shell".split()
DEPTHS = np.array([10, 24, 40, 56, 72, 88, 104, 120, 144, 168, 192, 224, 256, 288])


# The room-side view through each tall upper opening starts just past
# the stone around a square exterior recess. Weather and street glass
# remain on the actual recessed pane.
UPPER_CLEARANCE = {"0009AA18": 68., "0009DAF4": 60., "0009AA06": 68., "000A560F": 68.}


def glass_position(row):
    point = np.array([float(row[k]) for k in "XYZ"])
    if row["cell"] == "00087764" and row["ref"] in UPPER_CLEARANCE:
        point[:2] -= UPPER_CLEARANCE[row["ref"]] * np.array([float(row[k]) for k in ("NX", "NY")])
    return point


def read_table(file):
    with file.open(encoding="ascii", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def facade_lights(row, pieces, shell):
    """Recover the physical sash behind a calibrated Whiterun camera point."""
    point = np.array([float(row[k]) for k in "XYZ"])
    normal = np.array([float(row["NX"]),float(row["NY"]),0.])
    # Omit the separate crown mesh above each full-height pane.
    parts = [p for p in placed(pieces, shell) if abs(p.center[2]-point[2]) < 16]
    return physical_lights(parts, point, normal, int(row["base"], 16) in ROOFS)


# The reference replaces the root rotation of these exterior statics.
# Keep facade lights, weather probes and structural triangles in one space.
SHELL_TURNS = {
    "architecture/whiterun/wrbuildings/wrhousewind01.nif": 2,
    "dlc02/architecture/skaalvillage/dlc2skaalvilhousewind01.nif": 2,
    "architecture/solitude/sthe winking skeever.nif": 2,
    "architecture/solitude/sthalmorbarracks.nif": 2,
    "architecture/solitude/slighthouse01.nif": -1,
    "architecture/windhelm/whhjerim1.nif": -1,
    "architecture/windhelm/whclanshattershield.nif": 2,
    "architecture/windhelm/whviolagiorano.nif": 1,
}


def shell_rotation(name):
    quarters = SHELL_TURNS.get(name.lower().replace("\\", "/"))
    if quarters is not None:
        return np.rint(rotation(0., 0., quarters*np.pi/2))


class Buildings:
    """Cache local triangles only. The same farmhouse may appear in several holds."""
    def __init__(self, data, scratch, *, expansions=False):
        self.world = Map()
        self.world.read(data / "Skyrim.esm")
        if expansions:
            for master in ("Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm"):
                self.world.read(data / master, official=True)
        self.archive = Meshes(data, [], [])
        self.path = scratch / "building.nif"
        self.placed = defaultdict(list)
        self.fits = {}
        self.origins = {}
        self.missing = set()
        for r in self.world.refs.values():
            if r.world and r.base in self.world.meshes:
                self.placed[r.world].append(r)
        for world, refs in self.placed.items():
            self.origins[world] = np.array([ref.xyz for ref in refs])

    def load_fits(self, folder):
        path = folder / "Additional.tsv"
        self.fits = {tuple(r[k] for k in KEY): r for r in read_table(path)} if path.exists() else {}

    def include_owners(self, world, rows, selected):
        # Palace wings, towers and long halls can have their origin well
        # outside the search radius. Always include the actual facade.
        owners = {int(fit["exteriorRef"], 16) for r in rows
                  if (fit := self.fits.get(tuple(r[k] for k in KEY)))}
        if owners:
            for index, ref in enumerate(self.placed[world]):
                if ref.fid in owners:
                    selected[index] = True
                    owners.remove(ref.fid)
            if owners:
                raise ValueError(f"Missing building in world {world:08X}: {owners}")
        if rows[0]["cell"].startswith("03"):
            import HearthWindows
            HearthWindows.active(self, rows, selected)

    @lru_cache(maxsize=128)
    def local(self, name):
        from pyn.pynifly import NifFile
        raw = self.archive.load(name)
        if not raw:
            self.missing.add(name)
            return np.empty((0, 3, 3)), np.empty((0, 3))
        self.path.write_bytes(raw)
        nif = NifFile(str(self.path))
        panels, structure = [], []
        for shape in nif.shapes:
            faces = np.asarray(shape.tris, dtype=int)
            if not len(faces):
                continue
            texture = shape.textures.get("Diffuse", "").lower()
            if re.search(r"glow|decal|cobweb|vine|leaves|mist|smoke|snowdrift|waterfall", texture):
                continue
            verts = np.asarray(shape.verts, dtype=float)
            node = shape
            while node is not None:
                t = node.transform
                verts = verts @ np.array([r[:] for r in t.rotation]).T*t.scale + t.translation[:]
                node = node.parent
            if "window" in texture:
                panels.append(verts)
                continue
            structure.append(verts[faces])
        triangles = np.concatenate(structure) if structure else np.empty((0, 3, 3))
        glass = np.concatenate(panels) if panels else np.empty((0, 3))
        turn = shell_rotation(name)
        if turn is not None:
            triangles = triangles @ turn.T
            glass = glass @ turn.T
        return triangles, glass

    @lru_cache(maxsize=64)
    def glass(self, name):
        self.path.write_bytes(self.archive.load(name))
        panes = list(inspect(self.path))
        turn = shell_rotation(name)
        if turn is not None:
            return [replace(p, center=turn @ p.center, normal=turn @ p.normal) for p in panes]
        return panes

    def nearby(self, rows):
        # A covered walkway or awning can have a different reference from the shop.
        world = self.world.refs[int(rows[0]["linked"], 16)].world
        points = np.array([[float(r[k]) for k in "XYZ"] for r in rows])
        border = max(self.aperture(r)[3]*.5 for r in rows)
        lo = points.min(axis=0) - [460, 460, max(120, border)]
        hi = points.max(axis=0) + [460, 460, max(470, 420+border)]
        origins = self.origins[world]
        near = np.all((origins > lo-1900) & (origins < hi+1900), axis=1)
        self.include_owners(world, rows, near)
        chunks = []
        facade = False
        for i in np.flatnonzero(near):
            ref = self.placed[world][i]
            local, _ = self.local(self.world.meshes[ref.base])
            if not len(local):
                continue
            t = local @ rotation(*ref.angles).T*ref.scale + ref.xyz
            # Ignore vertical walls. Slopes, overhead beams and porch decks count.
            t = t[np.all((t.max(axis=1) >= lo) & (t.min(axis=1) <= hi), axis=1)]
            facade |= bool(len(t))
            cross = np.cross(t[:, 1]-t[:, 0], t[:, 2]-t[:, 0])
            use = (abs(cross[:, 2]) > .2*np.linalg.norm(cross, axis=1)) & (abs(cross[:, 2]) > .5)
            if use.any():
                chunks.append(t[use])
        if not facade:
            raise ValueError(f"No architecture around {rows[0]['editor']}")
        # The lower walls of Windhelm's palace have no canopy within the
        # vertical weather range. An empty roof set means unobstructed sky.
        return np.concatenate(chunks) if chunks else np.empty((0, 3, 3))

    def aperture(self, row):
        cell = int(row["cell"], 16)
        p = glass_position(row)
        n = np.array([float(row["NX"]), float(row["NY"]), 0.])
        n /= np.linalg.norm(n)
        width, height = float(row["w"]), float(row["h"])
        fit = self.fits.get(tuple(row[k] for k in KEY))
        if fit and row["cell"][:2] in ("02","03","04"):
            p[2] += float(fit.get("exteriorDZ") or 0.)
            width = float(fit.get("exteriorW") or width*float(row["scale"]))
            height = float(fit.get("exteriorH") or height*float(row["scale"]))
            return p, n, width, height, fit["exteriorRef"]
        if fit and (fit["exteriorW"] or row["status"] == "outward"):
            # Probe a fitted arch at the center of its usable rectangle.
            # A one-way opening is projected using the whole room scale.
            p[2] += float(fit["exteriorDZ"] or 0.)
            width = float(fit["exteriorW"] or width*float(row["scale"]))
            height = float(fit["exteriorH"] or height*float(row["scale"]))
            return p, n, width, height, fit["exteriorRef"]
        shell = "-"
        if cell in FACADES:
            r = self.world.refs[FACADES[cell].shell]
            pieces = self.glass(self.world.meshes[r.base])
            return (*spans(facade_lights(row, pieces, r)), f"{r.fid:08X}")
        if cell in SHOPS:
            # The render anchors include a raised eye point, and on Arcadia's
            # upper level a 64-unit push. Measure the physical sash instead.
            b = SHOPS[cell]
            r = self.world.refs[b.shell]
            _, vertices = self.local(self.world.meshes[r.base])
            target = b.openings[int(row["ref"], 16)]
            upper = int(row["base"], 16) in ROOFS
            pane = vertices[np.max(abs(vertices[:, :2]-target), axis=1) < (51 if upper else 24)]
            pane = pane[pane[:, 2] > 250] if upper else pane[pane[:, 2] < pane[:, 2].min()+180]
            physical = center(pane)
            if np.linalg.norm(physical[:2]-target) > 3:
                raise ValueError(f"Exterior window changed at {row['ref']}")
            p = r.xyz + rotation(*r.angles) @ physical * r.scale
            span = np.ptp(pane, axis=0) * r.scale
            width, height = span[:2].max(), span[2]
            shell = f"{r.fid:08X}"
        elif row["material"] == "clear":
            width += 5
            height += 5
        return p, n, width, height, shell


def trace(triangles, origins, directions):
    """Nearest two-sided intersection. All ray parameters are vertical rise."""
    a = triangles[:, 0]
    b, c = triangles[:, 1]-a, triangles[:, 2]-a
    normal = np.cross(b, c)
    norm2 = np.einsum("ij,ij->i", normal, normal)
    u, v = np.cross(c, normal)/norm2[:, None], np.cross(normal, b)/norm2[:, None]

    def project(points, basis):
        return np.einsum("ik,jk->ij", points, basis)

    def relative(basis):
        return project(origins, basis) - np.einsum("ij,ij->i", a, basis)

    denom = project(directions, normal)
    t = np.divide(-relative(normal), denom, out=np.zeros_like(denom), where=abs(denom) > 1.e-8)
    inside = (t > .1) & (t <= 420)
    s = relative(u)+t*project(directions, u)
    q = relative(v)+t*project(directions, v)
    inside &= (s >= -1.e-6) & (q >= -1.e-6) & (s+q <= 1.000001)
    return np.where(inside, t, np.inf).min(axis=1, initial=np.inf)


def measure(t, lo, hi, aperture):
    p, n, w, h, shell = aperture
    nearby = np.all((hi >= p-[440,440,h*.5]) & (lo <= p+[440,440,420+h*.5]), axis=1)
    # Local axes point out into the street, along the wall and straight up.
    basis = np.array([n, [-n[1], n[0], 0], [0, 0, 1]])
    local = (t[nearby]-p) @ basis.T
    keep = (local.max(axis=1)[:, 0] > 7) & (local.min(axis=1)[:, 0] < 430)
    keep &= (local.max(axis=1)[:, 1] > -240-w*.5) & (local.min(axis=1)[:, 1] < 240+w*.5)
    local = local[keep]

    lanes = np.array([-.35, 0, .35])*w
    probes = np.array([(x,y,0) for y in lanes for x in DEPTHS])
    # A uniform set of wind angles works across weather mods without assuming
    # that a particular town has a prevailing wind direction.
    angles = np.array([(lean, side*lean, 1.) for lean in (.08,.24,.44,.68,.95)
                       for side in (-.55, 0, .55)])
    samples = np.array([(8.,y,z) for y in lanes for z in (-.35*h, 0, .35*h)])
    orig = np.vstack((probes, np.repeat(samples, len(angles), axis=0)))
    dirs = np.vstack((np.tile([0.,0.,1.], (len(probes),1)), np.tile(angles, (len(samples),1))))
    hits = trace(local, orig, dirs)
    roof = np.median(hits[:len(probes)].reshape(3, -1), axis=0)
    # Require a broad, continuous low canopy. A projecting beam or a separate
    # shop across the street cannot qualify on a single blocked sample.
    covered = roof <= 230
    reach = float(DEPTHS[covered].max(initial=0))
    height = float(np.median(roof[covered])) if covered.any() else 0.
    clear = np.isinf(hits[len(probes):]).reshape(9,5,3).mean(axis=(0,2))
    rain = float(clear @ [.09,.23,.32,.24,.12])
    snow = float(clear @ [.06,.17,.25,.29,.23])
    if covered[1:8].all() and reach >= 120 and rain < .24:
        reason = "porch"
        rain = 0.
        snow = min(.08, snow)
    elif covered.any() or rain < .94:
        reason = "eave" if rain >= .20 else "recess"
    else:
        reason = "open"
    return [f"{rain:.3f}", f"{snow:.3f}", reason, f"{reach:.0f}", f"{height:.1f}",
            f"{clear.mean():.3f}", shell]


def generate(args):
    if args.pynifly:
        sys.path.insert(0, str(args.pynifly.resolve()))
    rows = read_table(args.windows)
    groups = defaultdict(list)
    for row in rows:
        groups[row["cell"], row["linked"]].append(row)
    results = {}
    with tempfile.TemporaryDirectory() as folder:
        buildings = Buildings(args.data, Path(folder))
        buildings.load_fits(args.windows.parent)
        for count, group in enumerate(groups.values(), 1):
            triangles = buildings.nearby(group)
            lo, hi = triangles.min(axis=1), triangles.max(axis=1)
            for row in group:
                key = tuple(row[k] for k in KEY)
                if key in results:
                    raise ValueError(f"Duplicate pane {key}")
                results[key] = measure(triangles, lo, hi, buildings.aperture(row))
                if row["status"] == "verified":
                    print(row["editor"], row["ref"], *results[key], flush=True)
            if count % 8 == 0:
                gc.collect()
                print(count, "entrances,", len(results), "windows", flush=True)
        if buildings.missing:
            raise ValueError(f"Missing meshes: {sorted(buildings.missing)}")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with args.out.open("w", encoding="ascii", newline="") as stream:
        writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
        writer.writerow(HEADER)
        for row in rows:
            key = tuple(row[k] for k in KEY)
            writer.writerow([*key, *results[key]])
    print(len(results), "windows", Counter(r[2] for r in results.values()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True)
    parser.add_argument("--pynifly", type=Path, help="Directory containing pyn/pynifly.py")
    parser.add_argument("--windows", type=Path, default=GENERATED/"Windows.tsv")
    parser.add_argument("--out", type=Path, default=GENERATED/"Shelter.tsv")
    generate(parser.parse_args())
