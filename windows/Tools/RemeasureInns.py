# SPDX-License-Identifier: GPL-3.0-or-later
"""Rebuild the end-wall windows at Moorside Inn and the Frozen Hearth.

From the source tree run RemeasureInns.py with Skyrim's Data directory, the
base or merged tables, and a separate output directory. Requires the sibling
survey modules, NumPy, lz4, PyNifly and embreex.
"""
import argparse
from collections import Counter
import csv
import io
from pathlib import Path
import tempfile

import numpy as np

import FindWindows as F
import WindowExterior as street
import WindowShelter as weather
import WindowSun as sun


# Interior, shell, east and west interior end sections.
INNS = (
    (0x138CE, 0x77E32, (0xE012C, 0xE012D)),
    (0x13814, 0x62EB6, (0xDDAD5, 0xDDAD6)),
)
FILES = ('Windows.tsv', 'Exterior.tsv', 'Shelter.tsv', 'Sun.tsv')
PAIRED = (-160, -96, -37, 37, 96, 160)
SLOTS = (-217, *PAIRED, 217)


def check(condition, message):
    if not condition:
        raise ValueError(message)


def fid(number):
    return f"{number:08X}"


def key(row):
    return tuple(row[k] for k in weather.KEY)


def point(row, names='XYZ'):
    return np.array([float(row[k]) for k in names])


def values(names, data):
    return {k: f"{v:.7f}" for k, v in zip(names.split(), data, strict=True)}


def read(folder, name):
    raw = (folder/name).read_bytes()
    rows = list(csv.DictReader(io.StringIO(raw.decode("utf-8-sig")), delimiter="\t"))
    check(raw.endswith(b"\n") and len(raw.splitlines()) == len(rows)+1, name)
    return raw, rows


def write(raw, rows, updates, additions):
    lines = raw.splitlines(keepends=True)
    header = lines[0].decode('utf-8-sig').strip().split('\t')

    def encode(row):
        check(row.keys() == set(header), 'Unexpected columns')
        return '\t'.join(row[k] for k in header).encode('ascii')

    for i, row in enumerate(rows, 1):
        if key(row) in updates:
            lines[i] = encode(updates[key(row)]) + lines[i][len(lines[i].rstrip(b'\r\n')):]
    end = b'\r\n' if lines[-1].endswith(b'\r\n') else b'\n'
    return b''.join(lines) + b''.join(encode(r) + end for r in additions)


def structure(buildings, ref):
    triangles, _ = buildings.local(buildings.world.meshes[ref.base])
    return triangles @ F.rotation(*ref.angles).T * ref.scale + ref.xyz


def clearance(triangles, position, normal, width, height):
    delta = np.array([450., 450., height])
    use = (triangles.max(axis=1) >= position-delta) & (triangles.min(axis=1) <= position+delta)
    samples = [position + normal*.02 + street.tangent(normal)*x*width + street.UP*z*height
               for x in (-.32, 0., .32) for z in (-.3, 0., .3)]
    with np.errstate(invalid='ignore', divide='ignore'):
        distances = weather.trace(triangles[np.all(use, axis=1)], np.array(samples),
                                  np.tile(normal, (len(samples), 1)))
    return np.count_nonzero(distances > 192)


def end_wall(buildings, ref, shell, sign, rooms, outside, inside, facade):
    world = buildings.world
    check(ref.cell and not ref.initially_disabled and shell.base == 0x9307D, 'Unexpected inn')
    check(abs(ref.scale-1.) < .001 and abs(shell.scale-1.) < .001, 'Unexpected scale')
    turn = F.rotation(*shell.angles)
    normal = turn[:, 0]*sign
    openings = {}
    for p in F.placed(buildings.glass(world.meshes[ref.base]), ref):
        if abs(p.normal[0]+sign) < .001:
            slot = round(p.center[1]-ref.xyz[1])
            check(slot not in openings, 'Repeated room sash')
            openings[slot] = p
    check(sorted(openings) == list(SLOTS), f'Unexpected room glass on {fid(ref.fid)}')
    exterior = {}
    for q in F.placed(buildings.glass(world.meshes[shell.base]), shell):
        local = turn.T @ (q.center-shell.xyz)
        if abs(local[0]-sign*765) < .02 and abs(local[2]-622) < .02:
            slot = round(local[1])
            check(slot not in exterior and q.normal @ normal > .999, 'Repeated street sash')
            exterior[slot] = q
    check(sorted(exterior) == list(PAIRED), 'Unexpected street glass')

    existing = {}
    for row in rooms:
        if row['ref'] != fid(ref.fid) or abs(float(row['nx'])) < .999:
            continue
        slot = round(float(row['y'])-ref.xyz[1])
        check(slot not in existing and slot in openings, 'Unexpected room slot')
        existing[slot] = row
    check(set(openings)-set(existing) <= ({217} if ref.fid == 0xDDAD5 else set()), 'Missing room anchor')
    mapped = {}
    for row in outside:
        if row['ref'] != fid(ref.fid):
            continue
        xyz = turn.T @ (point(row)-shell.xyz)
        if abs(xyz[0]-sign*765) > .02:
            continue
        slot = round(xyz[1])
        check(slot not in mapped and slot in exterior and row['shell'] == fid(shell.fid)
              and np.linalg.norm(point(row)-exterior[slot].center) < .02, 'Invalid street slot')
        mapped[slot] = row
    check(set(exterior)-set(mapped) <= {96}, 'Missing reference sash')
    check(all(key(mapped[i]) == key(existing[i]) for i in (-37, 37)), 'Center pair changed')

    room_rows = []
    for slot in SLOTS:
        pane = openings[slot]
        pos = pane.center + 1.15*pane.normal
        if slot in existing:
            row = dict(existing[slot])
        else:
            # The Frozen Hearth east wall has one extra piece of real glass
            # at the top-right corner without an exterior counterpart.
            row = dict(existing[-217])
            row.update(values('x y z nx ny w h', (*pos, *-pane.normal[:2], pane.w, pane.h)))
        check(row['base'] == fid(ref.base) and row['cell'] == fid(ref.cell) and
              row['material'] == 'sash' and float(row['nx'])*sign > .999 and
              np.linalg.norm(point(row, 'xyz')-pos) < .01 and
              np.linalg.norm(point(row, 'wh')-[pane.w, pane.h]) < .01, 'Interior frame mismatch')
        check(clearance(inside, pos, pane.normal, pane.w, pane.h) == 9, f'Room obstruction at {key(row)}')
        if slot in (-37, 37):
            check(np.linalg.norm(point(row)-exterior[slot].center) < .01, 'Center projection changed')
            continue
        if slot in exterior:
            glass = exterior[slot]
            check(abs(glass.w-pane.w) < .01, 'End sash width mismatch')
            target = glass.center
            row['status'] = 'candidate'
        else:
            # Preserve the room-only lights. Keep the same height and pitch
            # as their neighbors, clearing the beam at 781 on each return.
            target = shell.xyz + turn @ np.array([sign*782., slot, 622.])
            row['status'] = 'outward'
        row.update(values('X Y Z NX NY', (*target, *normal[:2])))
        check(clearance(facade, target, normal, pane.w, pane.h) == 9, f'Roof obstruction at {key(row)}')
        room_rows.append(row)

    anchors = {street.key(r): {'exteriorRef': fid(shell.fid)} for r in room_rows}
    street_rows = {}
    for measurement in street.measure(buildings, room_rows, anchors):
        row = dict(zip(street.HEADER, measurement, strict=True))
        slot = round((turn.T @ (point(row)-shell.xyz))[1])
        check(row['reason'] == 'open' and row['status'] == 'candidate'
              and slot not in street_rows, 'Obstructed or duplicate street pane')
        street_rows[slot] = row
    check(set(street_rows) == {-160, -96, 96, 160}, 'Missing matched sash')
    return room_rows, [(mapped.get(slot), row) for slot, row in street_rows.items()]


def measure(buildings, site, rows, exterior):
    cell, shell_id, refs = site
    shell = buildings.world.refs[shell_id]
    rooms = [r for r in rows if r['cell'] == fid(cell)]
    streets = [r for r in exterior if r['cell'] == fid(cell)]
    check(len(rooms) in (75, 76) and len(streets) in (70, 72), 'Unexpected inn layout')
    inside = np.concatenate([structure(buildings, r) for r in buildings.world.refs.values()
                             if r.cell == cell and r.base in buildings.world.meshes])
    facade = structure(buildings, shell)
    changes, views = [], []
    for sign, ref in zip((1, -1), refs):
        room, pairs = end_wall(buildings, buildings.world.refs[ref], shell, sign,
                               rooms, streets, inside, facade)
        changes.extend(room)
        views.extend(pairs)
    check(len(changes) == 12 and len(views) == 8, 'Unexpected repair count')
    matched = {key(r): r for old, r in views}
    roofs = buildings.nearby(changes)
    lo, hi = roofs.min(axis=1), roofs.max(axis=1)
    scene, meshes, origin = sun.geometry(buildings, changes)
    check(meshes and not buildings.missing, f'Missing architectural meshes {buildings.missing}')
    shelter, sunlight = [], []
    for room in changes:
        physical = matched.get(key(room))
        size = point(physical, 'WH') if physical else point(room, 'wh')
        aperture = (point(room), np.r_[point(room, ('NX','NY')), 0.], *size, fid(shell_id))
        with np.errstate(invalid='ignore', divide='ignore'):
            cover = weather.measure(roofs, lo, hi, aperture)
        mask = sun.visibility(scene, origin, aperture, 'sash')
        check(len(mask) == 221 and int(mask, 16) >= 0, 'Invalid sun visibility')
        shelter.append(dict(zip(weather.HEADER, (*key(room), *cover), strict=True)))
        sunlight.append(dict(zip(weather.KEY, key(room)), visibility=mask))
    return changes, views, shelter, sunlight


def generate(data, source, output):
    check(source.resolve() != output.resolve(), 'Supply a separate output directory')
    inputs = [read(source, name) for name in FILES]
    changes = [[] for name in FILES]
    with tempfile.TemporaryDirectory() as tmp:
        buildings = weather.Buildings(data, Path(tmp))
        buildings.archive.roots = []
        for site in INNS:
            result = measure(buildings, site, inputs[0][1], inputs[1][1])
            for collection, extra in zip(changes, result, strict=True):
                collection.extend(extra)

    files, parsed = {}, {}
    for name, (raw, rows), replacements in zip(FILES, inputs, changes, strict=True):
        counts = Counter(key(r) for r in rows)
        if name != 'Exterior.tsv':
            replacements = [(r if counts[key(r)] else None, r) for r in replacements]
        edits, additions = {}, []
        for old, row in replacements:
            if old is None:
                additions.append(row)
            else:
                check(counts[key(old)] == 1 and key(old) not in edits, 'Ambiguous original key')
                edits[key(old)] = row
        files[name] = write(raw, rows, edits, additions)
        parsed[name] = list(csv.DictReader(io.StringIO(files[name].decode('utf-8-sig')), delimiter='\t'))
    for cell, shell, _ in INNS:
        def select(name):
            return [r for r in parsed[name] if r['cell'] == fid(cell)]
        rooms, outside, shelter, sun_rows = map(select, FILES)
        keys = set(map(key, rooms))
        check(len(rooms) == len(keys) == len(shelter) == len(sun_rows) == 76
              and keys == set(map(key, shelter)) == set(map(key, sun_rows)), 'Weather coverage mismatch')
        matched = {key(r): r for r in rooms if r['status'] == 'candidate'}
        check(len(outside) == len(matched) == len(set(map(key, outside))) == 72 and
              set(map(key, outside)) == matched.keys(), 'Incomplete street pairs')
        check(len({tuple(point(r)) for r in outside}) == 72 and
              all(np.linalg.norm(point(r)-point(matched[key(r)])) < .02 for r in outside),
              'Mismatched street glass')
        print(f"{rooms[0]['editor']}: 72 exterior sashes, 76 interior sashes")
    output.mkdir(parents=True, exist_ok=True)
    for name, raw in files.items():
        (output/name).write_bytes(raw)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('data', type=Path)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    options = parser.parse_args()
    generate(options.data, options.source, options.output)

