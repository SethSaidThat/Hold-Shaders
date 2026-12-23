"""Survey Skyrim architecture for paired interior and exterior window surfaces.

Run with Python 3.10+, numpy, lz4 and PyNifly. Readbacks and extracted meshes
are private to this run. The report is an offline shortlist, never a load order.
"""
import argparse
from collections import Counter, defaultdict
import csv
from dataclasses import dataclass, replace
from functools import cache
import gc
import math
import mmap
from pathlib import Path
import re
from struct import unpack_from as unpack
import sys
import tempfile
import zlib

import lz4.frame
import numpy as np


def string(data):
    return data.rstrip(b"\0").decode("cp1252", errors="replace")


def u32(data, pos=0):
    return unpack("<I", data, pos)[0]


def records(db, pos, end, cell=0, world=0):
    while pos < end:
        tag, size, flags, fid = unpack("<4sIII", db, pos)
        if tag == b"GRUP":
            if size < 24 or pos + size > end:
                raise ValueError("Invalid group")
            if fid or db[pos+8:pos+12] in (b"STAT", b"MSTT", b"CELL", b"WRLD", b"DOOR"):
                yield from records(db, pos+24, pos+size, flags if fid == 6 else cell,
                                   flags if fid == 1 else world)
            pos += size
        else:
            yield tag, fid, flags, pos, cell, world
            pos += size + 24


def fields(db, pos):
    size, flags = unpack("<II", db, pos+4)
    data = db[pos+24:pos+24+size]
    if flags & 0x40000:
        data = zlib.decompress(data[4:])
    i = 0
    while i+6 <= len(data):
        key, n = unpack("<4sH", data, i)
        i += 6
        if key == b"XXXX":
            n = u32(data, i)
            key = data[i+4:i+8]
            i += 10
        yield key, data[i:i+n]
        i += n


@dataclass
class Ref:
    fid: int
    cell: int
    world: int
    base: int
    xyz: np.ndarray
    angles: tuple
    scale: float
    link: int
    landing: tuple
    modded: bool
    enable_parent: int = 0
    inverted: bool = False
    initially_disabled: bool = False


class Map:
    def __init__(self):
        self.mods = {}
        self.meshes, self.cells, self.doors, self.refs = {}, {}, set(), {}
        self.changed = set()

    def read(self, path, *, official=False):
        """Opt in to the original expansion masters for the DLC survey only.

        Keep conditional architecture available for inspection. Placed objects
        must still be enabled and loaded before the game draws their glass.
        """
        if official:
            order = ('skyrim.esm', 'update.esm', 'dawnguard.esm', 'hearthfires.esm', 'dragonborn.esm')
            if tuple(self.mods) + (path.name.lower(),) != order[:len(self.mods)+1]:
                raise ValueError('Unexpected expansion master order')
        with path.open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as db:
            if db[:4] != b"TES4":
                raise ValueError(f"Not a plugin: {path}")
            names = [string(data).lower() for k, data in fields(db, 0) if k == b"MAST"]
            if any(name not in self.mods for name in names):
                raise ValueError(f"{path.name} needs masters first: {names}")
            mod = len(self.mods)
            self.mods[path.name.lower()] = mod
            ids = [self.mods[n] << 24 for n in names] + [mod << 24]

            def resolve(fid):
                return (ids[fid >> 24] | (fid & 0xffffff)) if fid else 0

            for tag, fid, flags, offset, _, _ in records(db, 0, len(db)):
                if tag not in (b"CELL", b"DOOR", b"STAT", b"MSTT"):
                    continue
                fid = resolve(fid)
                if mod:
                    self.changed.add(fid)
                data = dict(fields(db, offset))
                if tag == b"CELL":
                    self.cells[fid] = string(data.get(b"EDID", b""))
                elif tag == b"DOOR":
                    self.doors.add(fid)
                else:
                    mesh = string(data.get(b"MODL", b"")).lower().replace("/", "\\")
                    architecture = "architecture\\" in mesh or (official and mesh.removeprefix("meshes\\").startswith(
                        ("dlc01\\", "dlc02\\", "byoh\\", "hearthfires\\")))
                    excluded = r"lod|destroyed|ruined" if official and mod >= 2 else r"lod|destroyed|ruined|dungeon"
                    if architecture and not re.search(excluded, mesh):
                        self.meshes[fid] = mesh.removeprefix("meshes\\")
                    else:
                        self.meshes.pop(fid, None)
            for tag, fid, flags, pos, cell, world in records(db, 0, len(db)):
                if tag != b"REFR" or not cell:
                    continue
                fid = resolve(fid)
                if mod:
                    self.refs.pop(fid, None)
                if flags & 0x20 or (flags & 0x800 and not (official and fid >> 24 >= 2)):
                    continue
                data = dict(fields(db, pos))
                if b"NAME" not in data or b"DATA" not in data:
                    continue
                base = resolve(u32(data[b"NAME"]))
                if base not in self.meshes and base not in self.doors:
                    continue
                transform = unpack("<6f", data[b"DATA"])
                scale = unpack("<f", data[b"XSCL"])[0] if b"XSCL" in data else 1.
                tele = data.get(b"XTEL")
                parent = data.get(b"XESP") if official else None
                self.refs[fid] = Ref(fid, resolve(cell), resolve(world), base,
                    np.array(transform[:3]), transform[3:], scale,
                    resolve(u32(tele)) if tele else 0, unpack("<6f", tele, 4) if tele else (),
                    bool(mod), resolve(u32(parent)) if parent else 0,
                    bool(parent and parent[4] & 1), bool(flags & 0x800))


class Meshes:
    def __init__(self, root, loose, archives):
        self.sources = {}
        self.roots = [*reversed(loose), root]
        for path in [*sorted(root.glob("Skyrim - Meshes*.bsa")), *archives]:
            with path.open("rb") as data:
                magic, version, _, flags, folders, _, _, names_len, _ = unpack("<4s8I", data.read(36))
                if magic != b"BSA\0" or version != 105:
                    raise ValueError(f"Expected an SSE BSA: {path}")
                counts = [u32(data.read(24), 8) for _ in range(folders)]
                entries = []
                for count in counts:
                    folder = string(data.read(data.read(1)[0])).lower().removeprefix("meshes\\")
                    for _ in range(count):
                        entries.append((folder, *unpack("<II", data.read(16), 8)))
                for (folder, size, offset), filename in zip(entries, data.read(names_len).split(b"\0")):
                    self.sources[folder+"\\"+string(filename).lower()] = path, flags, size, offset

    def load(self, name):
        if Path(name).is_absolute() or ".." in Path(name).parts:
            raise ValueError("Invalid mesh path")
        for root in self.roots:
            loose = root / "meshes" / name
            if loose.is_file():
                return loose.read_bytes()
        source = self.sources.get(name)
        if source is None:
            return None
        path, flags, size, offset = source
        with path.open("rb") as archive:
            archive.seek(offset)
            raw = archive.read(size & 0x3fffffff)
        if flags & 0x100:
            raw = raw[raw[0]+1:]
        if bool(size & 0x40000000) != bool(flags & 4):
            raw = lz4.frame.decompress(raw[4:])
        return raw


@dataclass
class Opening:
    center: np.ndarray
    normal: np.ndarray
    w: float
    h: float
    texture: str
    issues: tuple = ()
    ref: Ref | None = None


def panels(shape, texture):
    # Transform the full parent chain, including scaled and rotated kit pieces.
    verts = np.array(shape.verts, dtype=float)
    node = shape
    while node is not None:
        t = node.transform
        verts = verts @ np.array([r[:] for r in t.rotation]).T * t.scale + t.translation[:]
        node = node.parent
    yield from planar_panels(verts, np.array(shape.tris, dtype=int), texture)


def planar_panels(verts, triangles, texture):
    """Split transformed glass triangles into connected faces in the same plane."""
    if not len(triangles):
        return
    tri = verts[triangles]
    normals = np.cross(tri[:, 1]-tri[:, 0], tri[:, 2]-tri[:, 0])
    areas = np.linalg.norm(normals, axis=1)
    normals /= np.maximum(areas[:, None], 1.e-10)
    # Flood only across a shared edge, never across a frame corner or bevel.
    remaining = set(np.flatnonzero((areas > .001) & (abs(normals[:, 2]) < .12)))
    edges = defaultdict(list)
    neighbors = defaultdict(set)
    vertex_ids = [tuple(v) for v in np.round(verts, 2)]
    for i in remaining:
        a, b, c = (vertex_ids[v] for v in triangles[i])
        for pair in ((a,b), (b,c), (c,a)):
            adjacent = edges[tuple(sorted(pair))]
            for j in adjacent:
                if normals[i] @ normals[j] > .999:
                    neighbors[i].add(j)
                    neighbors[j].add(i)
            adjacent.append(i)
    while remaining:
        seed = remaining.pop()
        group = [seed]
        for i in group:
            for j in neighbors[i] & remaining:
                remaining.remove(j)
                group.append(j)
        pts = tri[group].reshape(-1, 3)
        n = normals[seed].copy()
        n[2] = 0
        n /= np.linalg.norm(n)
        basis = np.array([[n[1], -n[0], 0], [0, 0, 1], n])
        projected = pts @ basis.T
        lo, hi = projected.min(axis=0), projected.max(axis=0)
        width, height, thickness = hi-lo
        if width < 6 or height < 10 or width > 800 or height > 1000:
            continue
        ratio = areas[group].sum() / (2*width*height)
        issues = []
        if not .96 < ratio < 1.04:
            issues.append("irregular")
        if thickness > .8:
            issues.append("tilted")
        yield Opening((lo+hi) @ basis * .5, n, width, height, texture, tuple(issues))


def inspect(path):
    from pyn.pynifly import NifFile
    mesh = NifFile(str(path))
    for shape in mesh.shapes:
        tex = Path(shape.textures.get("Diffuse", "")).name.lower()
        if re.search(r"window|hhwin\d|stainedglass", tex) and not re.search("decal|glow|lod", tex):
            yield from panels(shape, tex)


def rotation(x, y, z):
    # Skyrim record rotation: clockwise around Z for a positive yaw.
    cx, cy, cz = np.cos((x, y, z))
    sx, sy, sz = np.sin((x, y, z))
    return (np.array([[cz, sz, 0], [-sz, cz, 0], [0, 0, 1]])
            @ np.array([[cy, 0, -sy], [0, 1, 0], [sy, 0, cy]])
            @ np.array([[1, 0, 0], [0, cx, sx], [0, -sx, cx]]))


def placed(parts, ref):
    transform = rotation(*ref.angles)
    for p in parts:
        n = transform @ p.normal
        if abs(n[2]) > .12:
            continue
        n[2] = 0
        n /= np.linalg.norm(n)
        yield replace(p, center=ref.xyz + transform @ p.center * ref.scale, normal=n,
                      w=p.w*ref.scale, h=p.h*ref.scale, ref=ref)


@cache
def family(tex):
    return re.split(r"win|stainedglass", tex, 1)[0]


def bearing(d, outside):
    # Depending on hinge placement, equivalent doors can differ by 180 degrees.
    # Use the two teleport landing vectors to choose the correct direction.
    angle = outside.angles[2] - d.angles[2] + math.pi
    if outside.link != d.fid:
        return angle, ("one_way",)
    aim = d.xyz[:2] - outside.landing[:2]
    exit_dir = d.landing[:2] - outside.xyz[:2]
    if min(np.linalg.norm(aim), np.linalg.norm(exit_dir)) < 8:
        return angle, ("short_landing",)
    delta = math.atan2(*exit_dir)-math.atan2(*aim)
    if math.cos(angle-delta) < 0:
        angle += math.pi
    return angle, (("uncertain_yaw",) if math.cos(angle-delta) < .70 else ())


@dataclass
class Match:
    door: Ref
    linked: Ref
    scale: float
    position: np.ndarray
    normal: np.ndarray
    target: Opening | None
    residual: float
    score: float
    issues: tuple


def align(panes, d, linked, outside):
    angle, issues = bearing(d, linked)
    turn = rotation(0, 0, angle)
    offsets = np.array([turn @ (p.center - d.xyz) for p in panes])
    normals = np.array([turn @ -p.normal for p in panes])
    radius = min(5500., np.linalg.norm(offsets, axis=1).max()*1.35+320)
    families = {family(p.texture) for p in panes}
    near = [p for p in outside if family(p.texture) in families
            and np.linalg.norm(p.center-linked.xyz) < radius]
    ratio = linked.scale / max(.01, d.scale)
    if not near:
        return [Match(d, linked, ratio, linked.xyz+delta*ratio, n, None, -1, 1.e6, issues)
                for delta, n in zip(offsets, normals)]

    centers = np.array([p.center-linked.xyz for p in near])
    directions = np.array([p.normal for p in near])
    dimensions = np.array([(p.w, p.h) for p in near])
    tests = []
    for normal, pane in zip(normals, panes):
        factors = dimensions / [pane.w, pane.h]
        same = np.array([family(p.texture) == family(pane.texture) for p in near])
        valid = (directions @ normal > .96) & same & (factors.min(axis=1) > .33)
        valid &= (factors.max(axis=1) < 2) & (abs(np.log(factors[:, 0]/factors[:, 1])) < .67)
        tests.append(np.flatnonzero(valid))

    # A single scale per entrance avoids stretching one window to fit an
    # unrelated building. Prefer the door ratio when scores are comparable.
    best = float("inf")
    options = sorted(set([ratio, 1., .65, .70, .75, .80, .85, .90, 1.10, 1.20, 1.25]))
    for scale in options:
        predicted = offsets*scale
        matches = []
        for i, candidates in enumerate(tests):
            if not len(candidates):
                matches.append((None, -1, 1.e6))
                continue
            diff = centers[candidates]-predicted[i]
            delta = np.linalg.norm(diff, axis=1)
            size = np.linalg.norm(np.log(dimensions[candidates]/[panes[i].w*scale, panes[i].h*scale]), axis=1)
            penalty = delta + size*38
            j = penalty.argmin()
            matches.append((near[candidates[j]], delta[j], penalty[j]))
        cost = np.mean([min(score, 190.) for _, _, score in matches]) + abs(scale-ratio)*19
        if cost < best:
            best = cost
            answer = [Match(d, linked, scale, linked.xyz+xyz, n, target, distance,
                            score + .008*np.linalg.norm(xyz), issues)
                      for xyz, n, (target, distance, score) in zip(predicted, normals, matches)]
    return answer


HEADER = ("cell door linked ref base x y z nx ny w h X Y Z NX NY scale status "
          "editor mesh texture exteriorRef residual flags").split()
EXCLUDE = re.compile(r"test|dummy|jail|bloodworks|cidhnamine|fortdunstad|prison|dungeon|hallof(the)?dead", re.I)


def identifier(value):
    return f"{value:08X}" if value is not None else "00000000"


def survey(world, pieces):
    inside, outside, doors = defaultdict(list), defaultdict(list), defaultdict(list)
    for ref in world.refs.values():
        target = world.refs.get(ref.link)
        if not ref.world and target and target.world and ref.base in world.doors:
            doors[ref.cell].append(ref)
        mesh = world.meshes.get(ref.base)
        if pieces.get(mesh):
            table, key = (outside, ref.world) if ref.world else (inside, ref.cell)
            table[key].extend(placed(pieces[mesh], ref))
    rows = []
    for cell in sorted(inside.keys() & doors.keys()):
        editor = world.cells.get(cell, "")
        if not editor or EXCLUDE.search(editor):
            continue
        group = inside[cell]
        proposals = []
        for d in doors[cell]:
            linked = world.refs[d.link]
            proposals.append(align(group, d, linked, outside[linked.world]))
        choices = [min(options, key=lambda m: m.score) for options in zip(*proposals)]
        used = set()
        for pane, match in sorted(zip(group, choices), key=lambda pair: pair[1].score):
            target, d, linked = match.target, match.door, match.linked
            reject = list(pane.issues + match.issues)
            notes = []
            if pane.w < 16 or pane.h < 20:
                reject.append("sliver")
            if len(doors[cell]) > 1:
                notes.append("multiple_exits")
            if target is None:
                reject.append("no_surface")
            elif match.residual > 110:
                reject.append("distant")
            elif id(target) in used:
                reject.append("duplicate")
            if target and target.issues:
                notes.append("exterior_trim")
            refs = [d, linked, pane.ref] + ([target.ref] if target else [])
            override = any(r.modded or r.base in world.changed or r.cell in world.changed for r in refs)
            if override:
                reject.append("plugin_review")
            if not reject:
                used.add(id(target))
            pos = target.center if target else match.position
            normal = target.normal if target else match.normal
            ids = [cell, d.fid, linked.fid, pane.ref.fid, pane.ref.base]
            values = [*pane.center, *-pane.normal[:2], pane.w, pane.h,
                      *pos, *normal[:2], match.scale]
            mesh = world.meshes[pane.ref.base]
            rows.append([*(identifier(0 if override else i) for i in ids),
                         *(f"{v:.5f}" for v in values), "skip" if reject else "candidate",
                         editor, mesh, pane.texture,
                         identifier(target.ref.fid if target and not override else 0),
                         f"{match.residual:.2f}", ",".join(reject+notes) or "ok"])
    return rows


def write_report(output, rows, failures, plugins):
    def clean(value):
        return re.sub(r"[^!-~]", "_", value)
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", encoding="ascii", newline="\n") as stream:
        for row in [HEADER, *rows]:
            assert len(row) == len(HEADER)
            stream.write("\t".join(map(clean, row)) + "\n")
    candidates = [row for row in rows if row[18] == "candidate"]
    counts = Counter(row[19] for row in candidates)
    found = Counter(row[19] for row in rows)
    overview = [
        "# Window survey", "",
        "The survey read " + ", ".join(plugins) + ".",
        f"It measured {len(rows):,} surfaces in {len(found)} named interiors linked to the outdoors.",
        f"{len(candidates):,} surfaces in {len(counts)} interiors passed the geometric checks.",
        f"Missing or unreadable architecture models totaled {len(failures)}.", "",
        "## Reading the results", "",
        "A candidate is an offline position to test. The scanner follows exterior door links, "
        "measures connected faces using window textures and rejects narrow strips, sloped faces "
        "and irregular outlines. Coordinates use Skyrim units and widths and heights are full spans. "
        "The interior normal points outside. A mesh can include the surrounding trim.", "",
        "Door rotations and arrival markers estimate the facing. Each entrance uses one fitted "
        "scale. Exterior matches require a similar material family, size and direction. The residual "
        "is the distance between the door prediction and the measured exterior surface. Matches "
        "over 110 units away are skipped. A residual of -1 marks an unmatched prediction.", "",
        "The survey cannot confirm an unobstructed view, the correct facade in a dense street, "
        "lighting, collision, occlusion planes or NPC visibility. Decorative glass can match. "
        "Additional plugins are for offline review. Rows involving them have zeroed IDs and are skipped. "
        "Loose mesh replacements can change the geometry. Interiors without exterior doors, "
        "dungeons, jail and test cells, and textures outside the known window families are omitted.", "",
        "## Coverage", "", "| Interior | Candidates | Measured |", "|---|---:|---:|"]
    overview += [f"| {name} | {counts[name]} | {found[name]} |" for name in sorted(found)]
    if failures:
        overview += ["", "## Missing or unreadable meshes", ""] + [f"- {f}" for f in failures]
    output.with_suffix(".md").write_text("\n".join(overview)+"\n", encoding="utf-8")
    print("\n".join(overview[3:6]))


def write_placements(master, discovery, output):
    """Record unmodified Skyrim.esm transforms even if the survey used overrides."""
    wanted = {}
    for table in (discovery, discovery.with_name("Whiterun.tsv")):
        if table == discovery or table.exists():
            with table.open(encoding="utf-8-sig", newline="") as src:
                for row in csv.DictReader(src, delimiter="\t"):
                    fid = int(row["ref"], 16)
                    if fid:
                        wanted[fid] = int(row["cell"], 16), int(row["base"], 16)
    poses = {}
    with master.open("rb") as src, mmap.mmap(src.fileno(), 0, access=mmap.ACCESS_READ) as db:
        for tag, fid, _, offset, cell, world in records(db, 0, len(db)):
            if tag != b"REFR" or fid not in wanted:
                continue
            row = dict(fields(db, offset))
            if world or wanted[fid] != (cell, u32(row[b"NAME"])):
                raise ValueError(f"Cell or base mismatch for {fid:08X}")
            pose = unpack("<6f", row[b"DATA"])
            scale = unpack("<f", row[b"XSCL"])[0] if b"XSCL" in row else 1.
            poses[fid] = (*pose, scale)
    if wanted.keys() != poses.keys():
        missing = ", ".join(identifier(i) for i in sorted(wanted.keys()-poses.keys()))
        raise ValueError(f"Missing Skyrim.esm placements: {missing}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", encoding="ascii", newline="\n") as dst:
        dst.write("ref\tx\ty\tz\trx\try\trz\tscale\n")
        for fid in sorted(poses):
            dst.write(identifier(fid) + "".join(f"\t{n:.9f}" for n in poses[fid]) + "\n")
    print(f"{len(poses)} Skyrim.esm placements written to {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True, help="Skyrim's Data folder")
    parser.add_argument("--pynifly", type=Path, help="Directory containing pyn/pynifly.py")
    parser.add_argument("--plugin", type=Path, action="append", default=[], help="Additional ESM/ESP, masters first")
    parser.add_argument("--loose", type=Path, action="append", default=[], help="Loose asset root containing meshes/")
    parser.add_argument("--bsa", type=Path, action="append", default=[], help="Additional SSE mesh archive")
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parents[1]/"Generated"/"Discovery.tsv")
    parser.add_argument("--placements", type=Path, help="Also save vanilla transforms for Discovery and Whiterun")
    args = parser.parse_args()
    if args.pynifly:
        sys.path.insert(0, str(args.pynifly.resolve()))
    world = Map()
    for name in [Path("Skyrim.esm"), *args.plugin]:
        world.read(args.data / name)
    sources = Meshes(args.data, args.loose, args.bsa)
    parts, failures = {}, []
    scratch = Path(tempfile.gettempdir()) / "LivingWindowsSurvey"
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as folder:
        temp = Path(folder)/"piece.nif"
        for name in sorted(set(world.meshes.values())):
            try:
                raw = sources.load(name)
                if raw is None:
                    failures.append(name)
                elif re.search(b"window|hhwin|stainedglass", raw.lower()):
                    temp.write_bytes(raw)
                    parts[name] = list(inspect(temp))
                    if len(parts) % 50 == 0:
                        gc.collect()
            except (OSError, ValueError, RuntimeError) as exc:
                failures.append(f"{name} ({type(exc).__name__})")
    write_report(args.out, survey(world, parts), failures, list(world.mods))
    if args.placements:
        write_placements(args.data/"Skyrim.esm", args.out, args.placements)


if __name__ == "__main__":
    main()
