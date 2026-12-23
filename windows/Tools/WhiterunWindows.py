"""Measure the Whiterun shop kit and export the window renderer's placement table.

Usage: python Tools/WhiterunWindows.py <Skyrim Data directory>
Dependencies: numpy, lz4. Only coordinates and form IDs are written.
"""
from __future__ import annotations

import argparse
from collections import Counter
from dataclasses import dataclass, replace
import math
import mmap
from pathlib import Path
from struct import unpack_from as unpack
import zlib

import lz4.frame
import numpy as np
from FindWindows import planar_panels, rotation


HEADER = "cell door linked ref base x y z nx ny w h X Y Z NX NY scale status"
ROOFS = {0x5D610, 0x6175E, 0x61761, 0x61762}
WINDOWS = {0x5D613, 0x5D614, 0x5D616} | ROOFS


@dataclass(frozen=True)
class Building:
    cell: int
    door: int
    shell: int
    # Nearest expected sash on the exterior mesh, in shell-local XY. The
    # interior kit is spaced independently, so match individual openings.
    openings: dict[int, tuple[int, int]]


BUILDINGS = (
    Building(0x165B3, 0x16607, 0x1BF79, {  # Belethor's General Goods
        0x5D210: (-334, 92), 0x5D20C: (-334, 270), 0x5D215: (-334, -278),
        0x5D224: (527, 78), 0x5D615: (527, -86),
        0x5D20B: (-96, 330), 0x5D216: (-96, -338),
        0x5D612: (-329, 287), 0x5D60D: (-329, 95),
        0x5D60C: (-329, -97), 0x5D60B: (-329, -295),
    }),
    Building(0x165B6, 0x165C9, 0x4CC29, {  # Arcadia's Cauldron
        0x5D25C: (-282, -334), 0x5D257: (-104, -334), 0x5D253: (266, -334),
        0x5D26D: (-90, 527), 0x5D26B: (74, 527),
        0x5D252: (-342, -96), 0x5D25D: (326, -96),
        0x5D255: (-291, -326), 0x61760: (-106, -326),
        0x6175F: (89, -326), 0x5D25B: (269, -326),
    }),
    Building(0x1605E, 0x16072, 0x2CC60, {  # The Bannered Mare
        0x5D637: (-2, 334), 0x5D634: (176, 334), 0x5D638: (354, 334),
        0x5D650: (-592, 143), 0x5D651: (-400, 143), 0x5D652: (-208, 143),
        0x5D65C: (-400, -142), 0x5D65B: (-208, -142),
    }),
    Building(0x165AF, 0x16647, 0x3CDEF, {  # House of Clan Battle-Born
        0x56F9B: (-446, -200), 0x56F9D: (-446, -22), 0x56F9C: (-446, 156),
        0x56FA0: (408, -194), 0xCB6A0: (408, -16), 0x56F9E: (408, 162),
        0x56FA6: (-194, -446), 0x56FA5: (162, -446),
        0x56FA2: (-200, 408), 0x56FA1: (156, 408),
    }),
    Building(0x15207, 0x15C2A, 0x7CD57, {  # Honningbrew Meadery
        0x7CD88: (192, -790), 0x7CD87: (384, -790),
        0x7CD73: (-814, 24), 0x7CD7B: (-46, 408),
        0x7CD75: (-576, 262), 0x7CD76: (-384, 262),
        0x7CD7D: (192, 646), 0x7CD7E: (384, 646),
        0x7D685: (622, -552), 0x7CD83: (622, -360),
        0x7D686: (622, 408), 0x7D68C: (814, 24),
    }),
)

# Additional reversed pieces in Honningbrew's partition have no separate
# exterior counterparts. Retain the references for audits, without a view.
PARTITION = {0xF2ACE, 0xF2ACD, 0xF2ACC}


@dataclass(frozen=True)
class Facade:
    door: int
    shell: int
    # Interior reference, expected base, number of separate glass faces.
    walls: tuple[tuple[int, int, int], ...]


# The end bays have several panes on each angled wall. The upper windows
# use either a row of three peaked lights or one continuous transom.
FACADES = {
    0x165B2: Facade(0x16617, 0x3DE2F, ((0x6B05C,0x6B05B,5), (0x6B05D,0x6B05B,5))),
    0x1DB4E: Facade(0x1DB63, 0x22E47, ((0x617C6,0x61761,1), (0x617D1,0x6175E,1),
                                        (0x617CC,0x61762,1))),
    0x165B7: Facade(0x165C7, 0x1CD26, ((0x5D1C6,0x5D1D1,1),)),
}


def esm_records(db, start, end, cell=None):
    """Walk the static and placement groups, retaining the owning cell ID."""
    i = start
    while i < end:
        tag, size, flags, key = unpack("<4sIII", db, i)
        if tag == b"GRUP":
            if size < 24 or i+size > end:
                raise ValueError("Malformed ESM group")
            if key or db[i+8:i+12] in (b"STAT", b"CELL", b"WRLD"):
                yield from esm_records(db, i+24, i+size, flags if key == 6 else cell)
            i += size
        else:
            if tag in (b"REFR", b"STAT"):
                yield key, cell, i
            i += size+24


def fields(db, i):
    size, flags = unpack("<II", db, i+4)
    raw = db[i+24:i+24+size]
    if flags & 0x40000:
        raw = zlib.decompress(raw[4:])
    out = {}
    i = 0
    while i < len(raw):
        tag, size = unpack("<4sH", raw, i)
        i += 6
        if tag == b"XXXX":
            size, tag = unpack("<I4s", raw, i)
            i += 10
        out[tag] = raw[i:i+size]
        i += size
    return out


def form(record, key=b"NAME"):
    return unpack("<I", record[key])[0]


def load_records(data):
    cells = {b.cell for b in BUILDINGS}
    walls = {ref: (cell, base) for cell, b in FACADES.items() for ref, base, _ in b.walls}
    with (data/"Skyrim.esm").open("rb") as source, mmap.mmap(source.fileno(), 0, access=mmap.ACCESS_READ) as db:
        index = {}
        records = {}
        windows = {}
        for key, cell, i in esm_records(db, 0, len(db)):
            index[key] = i
            if key in walls:
                records[key] = fields(db, i)
                if (cell, form(records[key])) != walls[key]:
                    raise ValueError(f"Unexpected wall {key:X}")
            if cell in cells:
                record = fields(db, i)
                if b"NAME" in record and form(record) in WINDOWS:
                    records[key], windows[key] = record, cell
        expected = {ref: b.cell for b in BUILDINGS for ref in b.openings}
        expected.update(dict.fromkeys(PARTITION, 0x15207))
        if windows != expected:
            raise ValueError(f"Window references differ: {set(windows.items()) ^ set(expected.items())}")
        meshes = WINDOWS | {base for _, base in walls.values()}
        for b in (*BUILDINGS, *FACADES.values()):
            records[b.shell] = fields(db, index[b.shell])
            meshes.add(form(records[b.shell]))
            door = records[b.door] = fields(db, index[b.door])
            linked = form(door, b"XTEL")
            records[linked] = fields(db, index[linked])
            if form(records[linked], b"XTEL") != b.door:
                raise ValueError(f"Unpaired entrance {b.door:X}")
        paths = {key: "meshes/" + fields(db, index[key])[b"MODL"].rstrip(b"\0").decode(
            "ascii").lower().replace("\\", "/") for key in meshes}
    return records, paths


def mesh_files(data, paths):
    """Read vanilla SSE meshes directly, keeping the game assets in memory."""
    need = {p: key for key, p in paths.items()}
    for archive in sorted(data.glob("Skyrim - Meshes*.bsa")):
        with archive.open("rb") as file:
            magic, version, offset, flags, dirs, count, _, length, _ = unpack("<4s8I", file.read(36))
            if magic != b"BSA\0" or version != 105:
                raise ValueError(f"Expected SSE archive: {archive.name}")
            file.seek(offset)
            sizes = [unpack("<I", file.read(24), 8)[0] for _ in range(dirs)]
            entries = []
            for size in sizes:
                folder = file.read(file.read(1)[0]).rstrip(b"\0").decode("cp1252").lower().replace("\\", "/")
                entries.extend((folder, *unpack("<II", file.read(16), 8)) for _ in range(size))
            names = file.read(length).rstrip(b"\0").split(b"\0")
            if len(names) != count:
                raise ValueError("Incomplete BSA file index")
            for (folder, size, offset), name in zip(entries, names, strict=True):
                path = folder + "/" + name.decode("cp1252").lower()
                if path not in need:
                    continue
                file.seek(offset)
                raw = file.read(size & 0x3fffffff)
                if flags & 0x100:
                    raw = raw[1+raw[0]:]
                if bool(flags & 4) != bool(size & 0x40000000):
                    raw = lz4.frame.decompress(raw[4:])
                yield need.pop(path), raw
                if not need:
                    return
    raise ValueError(f"Missing meshes: {sorted(need)}")


def blocks(raw):
    """SSE 20.2.0.7, Bethesda stream 100."""
    i = raw.index(b"\n")+1
    version, endian, user, count, stream = unpack("<IBIII", raw, i)
    if (version, endian, user, stream) != (0x14020007, 1, 12, 100):
        raise ValueError("Unsupported NIF header")
    i += 17
    for _ in range(3):
        i += 1+raw[i]
    type_count = unpack("<H", raw, i)[0]
    i += 2
    types = []
    for _ in range(type_count):
        n = unpack("<I", raw, i)[0]
        types.append(raw[i+4:i+4+n])
        i += 4+n
    tags = unpack(f"<{count}H", raw, i)
    lengths = unpack(f"<{count}I", raw, i+count*2)
    i += count*6
    strings = unpack("<I", raw, i)[0]
    i += 8
    for _ in range(strings):
        i += 4+unpack("<I", raw, i)[0]
    i += 4+4*unpack("<I", raw, i)[0]
    for tag, size in zip(tags, lengths, strict=True):
        yield types[tag], raw[i:i+size]
        i += size


def shapes(raw):
    """The vanilla static kit uses root-level, unskinned BSTriShape blocks."""
    parts = list(blocks(raw))
    for kind, block in parts:
        if kind != b"BSTriShape":
            continue
        extra = 4*unpack("<I", block, 4)[0]
        transform = unpack("<13f", block, 16+extra)
        shader = unpack("<I", block, 92+extra)[0]
        desc, nf, nv, size = unpack("<QHHI", block, 100+extra)
        stride = 4*(desc & 15)
        if size != nv*stride + nf*6 or stride < 12:
            raise ValueError("Unexpected SSE vertex layout")
        points = np.ndarray((nv, 3), "<f4", block, 116+extra, strides=(stride, 4))
        points = points @ np.reshape(transform[3:12], (3, 3)).T * transform[12] + transform[:3]
        faces = np.ndarray((nf, 3), "<u2", block, 116+extra+nv*stride)
        # In this static kit each shader is followed by its texture set.
        window = shader+1 < len(parts) and parts[shader+1][0] == b"BSShaderTextureSet" and (
            b"wrwindows01.dds" in parts[shader+1][1].lower())
        yield window, points, faces


def position(record):
    x, y, z, pitch, roll, yaw = unpack("<6f", record[b"DATA"])
    if abs(pitch)+abs(roll) > .001:
        raise ValueError("Window is tilted")
    c, s = math.cos(yaw), math.sin(yaw)
    scale = unpack("<f", record[b"XSCL"])[0] if b"XSCL" in record else 1.0
    return np.array([x, y, z]), np.array([[c, s, 0], [-s, c, 0], [0, 0, 1]]), scale


def center(points):
    return (points.min(0)+points.max(0))*.5


def interior(record, points, *, full_glass=False):
    pos, rotation, scale = position(record)
    roof = form(record) in ROOFS
    # Local wall frames have a single flat glass plane at +/-120 or +128.
    local = center(points)
    axis = np.argmin(np.ptp(points[:, :2], axis=0))
    normal = np.zeros(3)
    normal[axis] = np.sign(local[axis])
    local[2] -= 0 if roof else 1
    p = pos+rotation @ (local-.9*normal)*scale
    if full_glass:
        # Cover all the original glass without moving the calibrated camera.
        # Its centre is also the key for exterior sections, sun and shelter.
        width = np.ptp(points[:, 1-axis])
        height = 2 * np.abs(points[:, 2] - local[2]).max()
    else:
        width, height = (128, 49) if roof else (50.6, 211)
    return p, np.round(rotation @ normal), width*scale, height*scale


def exterior(record, points, target, roof):
    pos, rotation, scale = position(record)
    # Narrow sashes on the street are separate from the short transom panes.
    radius = 51 if roof else 24
    pane = points[np.max(np.abs(points[:, :2]-target), axis=1) < radius]
    if roof:
        pane = pane[pane[:, 2] > 250]
    else:
        low = pane[:, 2].min()
        pane = pane[pane[:, 2] < low+180]
    p = center(pane)
    if np.linalg.norm(p[:2]-target) > 3:
        raise ValueError(f"Window no longer aligns at {target}")
    axis = np.argmin(np.ptp(pane[:, :2], axis=0))
    normal = np.zeros(3)
    normal[axis] = np.sign(p[axis])
    if not roof:
        # Keep street eye height level with the prototype, relative to the sill.
        p[2] = pane[:, 2].min()+88.93677
    return pos+rotation @ p*scale, rotation @ normal, scale


def rows(records, meshes):
    for b in BUILDINGS:
        shell = records[b.shell]
        linked = form(records[b.door], b"XTEL")
        openings = b.openings.copy()
        if b.cell == 0x15207:
            openings.update(dict.fromkeys(sorted(PARTITION)))
        for ref, target in openings.items():
            record = records[ref]
            base = form(record)
            pos, normal, w, h = interior(record, meshes[base], full_glass=b.cell == 0x165B3)
            if target is None:
                anchor, facing, scale, status = np.zeros(3), np.array([1, 0, 0]), 1, "skip"
            else:
                anchor, facing, scale = exterior(shell, meshes[form(shell)], target, base in ROOFS)
                if b.cell == 0x165B6 and base in ROOFS:
                    # The upper beams extend 79 units beyond Arcadia's wall.
                    # The renderer clips a further 21 units past this origin.
                    anchor += 64*scale*facing
                scale /= position(record)[2]
                status = "candidate"
            if ref == 0x5D210:
                if np.linalg.norm(pos-[-257.3521, -631.1, 187.5]) > .01 or np.linalg.norm(
                        anchor-[24303.586, -8380.254, -3276.5]) > .1:
                    raise ValueError("Market calibration changed")
                pos = (-257.3521, -631.1, 187.5)
                anchor, facing, status = (24303.586, -8380.254, -3276.5), (.8660254, .5), "verified"
            ids = (b.cell, b.door, linked, ref, base)
            values = (*pos, *normal[:2], w, h, *anchor, *facing[:2], scale)
            yield [*(f"{key:08X}" for key in ids), *(f"{v:.7f}" for v in values), status]


def physical_lights(pieces, target, normal, peaked):
    """Find a single sash or its three lights near a horizontal anchor."""
    selected = [p for p in pieces if p.normal @ normal > .96 and
                np.linalg.norm((p.center-target)[:2]) < (46 if peaked else 60)]
    if len(selected) != (3 if peaked else 1):
        raise ValueError(f"Ambiguous exterior window at {target}")
    return selected


def spans(lights):
    normal = np.mean([p.normal for p in lights], axis=0)
    normal /= np.linalg.norm(normal)
    point = np.mean([p.center for p in lights], axis=0)
    tangent = np.array([-normal[1], normal[0], 0.])
    ends = np.array([(p.center-point) @ tangent + side*p.w/2
                     for p in lights for side in (-1, 1)])
    point += tangent*((ends.max()+ends.min())*.5)
    return point, normal, np.ptp(ends), max(p.h for p in lights)


def facade_rows(records, surfaces):
    def panes(ref):
        record = records[ref]
        xyz, rot, scale = position(record)
        for p in surfaces[form(record)]:
            yield replace(p, center=xyz+rot @ p.center*scale, normal=rot @ p.normal,
                          w=p.w*scale, h=p.h*scale)

    for cell, b in FACADES.items():
        door = records[b.door]
        linked = form(door, b"XTEL")
        a = unpack("<6f", door[b"DATA"])
        z = unpack("<6f", records[linked][b"DATA"])
        turn = rotation(0, 0, z[5]-a[5]+math.pi)
        exterior = list(panes(b.shell))
        used = set()
        for ref, base, count in b.walls:
            walls = list(panes(ref))
            if len(walls) != count or any(p.issues for p in walls):
                raise ValueError(f"Unexpected glass on wall {ref:X}")
            for p in walls:
                upper = p.h < 60
                peaked = base in ROOFS
                normal = -p.normal
                point = p.center-.9*normal
                if not upper:
                    point[2] -= 1
                w, h = (128., 49.) if upper else (p.w-2.7, 211.)
                # Only the horizontal spacing scales with the linked door.
                # Heights come from the exterior shell itself.
                target = z[:3] + turn @ (p.center-a[:3])*.66
                height = 30 if peaked else (50 if upper else 148.5)
                parts = [q for q in exterior if abs(q.h-height) < 1]
                lights = physical_lights(parts, target, turn @ normal, peaked)
                for q in lights:
                    key = tuple(q.center)
                    if key in used:
                        raise ValueError(f"Reused glass at {key}")
                    used.add(key)
                anchor, facing, _, _ = spans(lights)
                if not upper:
                    # Same eye and trim offsets as the market sashes.
                    anchor += 2*facing
                    anchor[2] += 10.916
                scale = position(records[b.shell])[2] / position(records[ref])[2]
                keys = cell, b.door, linked, ref, base
                values = *point, *normal[:2], w, h, *anchor, *facing[:2], scale
                yield [*(f"{k:08X}" for k in keys), *(f"{v:.7f}" for v in values), "candidate"]


def generate(data, dest):
    records, paths = load_records(data)
    meshes, surfaces = {}, {}
    extra = {form(records[b.shell]) for b in FACADES.values()}
    extra.update(base for b in FACADES.values() for _, base, _ in b.walls)
    for key, raw in mesh_files(data, paths):
        glass = [(points, faces) for window, points, faces in shapes(raw) if window]
        if len(glass) != 1:
            raise ValueError(f"Could not identify glass on {paths[key]}")
        meshes[key] = glass[0][0]
        if key in extra:
            surfaces[key] = list(planar_panels(*glass[0], "wrwindows01.dds"))
    table = [*rows(records, meshes), *facade_rows(records, surfaces)]
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_text("".join("\t".join(row)+"\n" for row in [HEADER.split(), *table]),
                    encoding="ascii", newline="\n")
    print(f"{dest}: {len(table)} rows, {dict(Counter(r[-1] for r in table))}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path)
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parents[1]/"Generated"/"Whiterun.tsv")
    args = parser.parse_args()
    generate(args.data, args.out)
