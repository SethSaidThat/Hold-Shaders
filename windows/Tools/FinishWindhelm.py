# SPDX-License-Identifier: GPL-3.0-or-later
"""Fit Windhelm's timber arches. Supply Data, the prior tables and a new directory."""
import argparse
import csv
import tempfile
from collections import defaultdict
from pathlib import Path
import numpy as np
import WindowShelter as shelter
import WindowSun as sun
from RemeasureHoldWindows import KEY, TABLES, key, require, runtime_key, validate_apertures

# Interior height and full exterior opening measured on the vanilla panes,
# indexed in input order. A zero pair is a room-only view.
BANKS = {
    0x7904E: ((480.853, 23.99, 41.18), (480.876, 25.47, 41.16), (480.778, 23.99, 41.31)),
    0x7904F: ((480.778, 23.99, 41.18), (480.876, 25.47, 41.16), (480.853, 23.99, 41.31)),
    0x79057: ((480.853, 23.99, 41.18), (480.876, 25.47, 41.16), (480.778, 23.99, 41.31)),
    0x79059: ((243.031, 26.3, 45.56), (243.129, 26.3, 45.51), (243.105, 26.3, 45.66)),
    0x7905B: ((480.778, 23.99, 41.18), (480.876, 25.47, 41.16), (480.853, 23.99, 41.31)),
    0x79069: ((499.031, 18.21, 33.79), (499.129, 19.34, 33.67), (499.105, 18.21, 33.68)),
    0x7BB17: ((179.031, 26.3, 45.71), (179.129, 26.3, 45.51), (179.105, 26.3, 45.56)),
    0x7BB18: ((179.031, 26.3, 45.71), (179.129, 26.3, 45.51), (179.105, 26.3, 45.56)),
    0x7BB1C: ((435.129, 26.3, 45.51), (435.031, 26.3, 45.71), (435.105, 26.3, 45.56)),
    0x7BB2D: ((435.031, 22.26, 41.31), (435.129, 22.26, 41.18), (435.105, 23.64, 41.16)),
    0x7BB3A: ((435.105, 18.21, 33.68), (435.031, 18.21, 33.79), (435.129, 19.34, 33.67)),
    0x7D135: ((736.853, 28.71, 48.14),),
    0x7D137: ((736.778, 0.0, 0.0), (736.876, 0.0, 0.0), (736.853, 28.71, 48.14)),
    0x7D139: ((736.778, 28.71, 48.14), (736.876, 0.0, 0.0)),
    0x7D1C0: ((736.876, 25.3, 47.66), (736.853, 25.3, 47.66), (736.778, 28.43, 47.66)),
    0x7D304: ((371.105, 41.21, 70.73), (371.129, 43.76, 70.7), (371.031, 41.21, 70.97)),
    0x7D305: ((371.105, 41.21, 70.97), (371.129, 43.76, 70.7), (371.031, 41.21, 70.73)),
    0x7D306: ((371.031, 41.21, 70.97), (371.129, 43.76, 70.7), (371.105, 41.21, 70.73)),
    0x7D307: ((371.031, 41.21, 70.73), (371.129, 43.76, 70.7), (371.105, 41.21, 70.97)),
    0x815FE: ((1888.853, 18.21, 33.68), (1888.876, 18.21, 33.79), (1888.778, 19.34, 33.67)),
    0xDA26A: ((435.105, 18.21, 33.68), (435.129, 19.34, 33.67), (435.031, 18.21, 33.79)),
    0xDA26B: ((435.031, 18.21, 33.68), (435.129, 18.21, 33.79), (435.105, 19.34, 33.65)),
    0xDA271: ((435.105, 18.21, 33.68), (435.129, 18.21, 33.79), (435.031, 19.34, 33.67)),
}


def lateral(row, street=False):
    nx, ny, x, y = ('NX', 'NY', 'X', 'Y') if street else ('nx', 'ny', 'x', 'y')
    return round(float(row[nx]))*float(row[y]) - round(float(row[ny]))*float(row[x])


def update(rooms, street):
    faces = {key(r): r for r in street}
    for ref, dimensions in BANKS.items():
        bank = [p for p in rooms if int(p['ref'], 16) == ref]
        require(len(bank) == len(dimensions) and all(
            p['editor'].startswith('Windhelm') and abs(float(p['w'])-20.511) < .01
            for p in bank), f'Unexpected bank {ref:08X}')
        ordered = []
        for r, (z, width, height) in zip(bank, dimensions, strict=True):
            f = faces.get(key(r))
            require(bool(f) == bool(width) and abs(float(r['z'])+3.42-z) < .02,
                    f'Unexpected pane {ref:08X}')
            r.update(z=f'{z:.7f}', w='26.3000000', h='45.6000000')
            if not f:
                continue
            # Windows keeps the true centre. Exterior used the lower chord.
            f.update({k: r[k] for k in ('z', 'X', 'Y', 'Z', 'NX', 'NY')})
            f.update(W=f'{width:.7f}', H=f'{height:.7f}', bias='0.8500000')
            ordered.append((r, f, f.copy()))
        panes = sorted(ordered, key=lambda item: lateral(item[0]))
        frames = sorted((item[2] for item in ordered), key=lambda item: lateral(item, True))
        for (r, f, _), frame in zip(panes, frames, strict=True):
            f.update({k: v for k, v in frame.items() if k not in KEY})
            r.update({k: frame[k] for k in ('X', 'Y', 'Z', 'NX', 'NY')})
            w = float(f['W'])
            scale = (1.6 if w > 40. else .707 if w < 20. else
                     .865 if ref == 0x7BB2D else .93 if w < 26. and ref != 0x7D1C0 else
                     1.07 if w > 28. else 1.)
            r['scale'] = f'{scale:.7f}'


def exposure(data, tables, original, original_street):
    rooms, street = tables['Windows'], tables['Exterior']
    changed = [i for i, row in enumerate(rooms) if i >= len(original) or row != original[i]]
    replaced = {key(original[i]) for i in changed if i < len(original)}
    moved = [r != original_street[i] if i < len(original_street) else True
             for i, r in enumerate(street)]
    validate_apertures([r for r in original if key(r) not in replaced], [rooms[i] for i in changed], False)
    validate_apertures([r for r, m in zip(street, moved) if not m],
                       [r for r, m in zip(street, moved) if m], True)
    faces = {key(f): f for f in street}
    owners = {r['cell']: r['shell'] for r, m in zip(street, moved) if m}
    index = {name: {key(r): j for j, r in enumerate(tables[name])} for name in ('Shelter', 'Sun')}
    sites, groups = {}, defaultdict(list)
    for i in changed:
        r = rooms[i]
        face = faces.get(key(r))
        shell = owners[r['cell']]
        if not face and r['ref'] in ('0007D137', '0007D139'):
            width, height = (float(r[k])*float(r['scale']) for k in 'wh')
        else:
            require(face and face['shell'] == shell, 'Missing or wrong facade')
            width, height = float(face['W']), float(face['H'])
        n = np.array([float(r['NX']), float(r['NY']), 0.])
        point = np.array([float(r[k]) for k in 'XYZ'])
        sites[key(r)] = point, n / np.linalg.norm(n), width, height, shell
        groups[shell].append(i)
    with tempfile.TemporaryDirectory() as work, np.errstate(invalid='ignore', divide='ignore'):
        buildings = shelter.Buildings(data, Path(work))
        buildings.archive.roots.clear()
        buildings.fits = {k: {'exteriorRef': v[-1]} for k, v in sites.items()}
        buildings.aperture = lambda r: sites[key(r)]
        for shell, indices in groups.items():
            bank = [rooms[i] for i in indices]
            roof = buildings.nearby(bank)
            lo, hi = roof.min(axis=1), roof.max(axis=1)
            scene, meshes, origin = sun.geometry(buildings, bank)
            for i in indices:
                r = rooms[i]
                site = sites[key(r)]
                weather = shelter.measure(roof, lo, hi, site)
                lighting = sun.visibility(scene, origin, site, r['material'])
                require(weather[-1] == shell and len(lighting) == len(sun.SKY), 'Invalid weather data')
                fields = {k: r[k] for k in KEY}
                for name, record in [('Sun', dict(fields, visibility=lighting)),
                                     ('Shelter', dict(fields, **dict(zip(shelter.HEADER[5:], weather, strict=True))))]:
                    if i < len(original):
                        tables[name][index[name][key(original[i])]] = record
                    else:
                        tables[name].append(record)
            del scene, meshes
        require(not buildings.missing, f'Missing meshes {buildings.missing}')


def generate(data, source, output):
    require(source.resolve() != output.resolve(), 'Use separate map directories')
    tables = {}
    for name in TABLES:
        with (source / (name + '.tsv')).open(encoding='utf-8-sig', newline='') as f:
            tables[name] = list(csv.DictReader(f, delimiter='\t'))
    rooms, street = tables['Windows'], tables['Exterior']
    previous = [r.copy() for r in rooms]
    faces = [r.copy() for r in street]
    update(rooms, street)
    exposure(data, tables, previous, faces)
    ids = set(map(runtime_key, rooms))
    require(len(ids) == len(rooms) and set(map(runtime_key, street)) <= ids and
            all(len(tables[t]) == len(ids) and set(map(runtime_key, tables[t])) == ids
                for t in ('Shelter', 'Sun')), 'Inconsistent window keys')
    output.mkdir(parents=True, exist_ok=True)
    with (output.parent / 'WindhelmReport.csv').open('w', encoding='utf-8', newline='') as f:
        log = csv.writer(f)
        log.writerow(('Building', 'Reference', 'Position', 'Status', 'X', 'Y', 'Z', 'Width', 'Height'))
        owner = {r['cell']: r['editor'] for r in rooms}
        for prefix, current, old, fields in [('I', rooms, previous, 'xyzwh'), ('E', street, faces, 'XYZWH')]:
            for i, (r, before) in enumerate(zip(current, old, strict=True), 1):
                if r != before:
                    log.writerow((owner[r['cell']], r['ref'], prefix+str(i), r['status'], *(r[k] for k in fields)))
    for name, rows in tables.items():
        with (output / (name + '.tsv')).open('w', encoding='utf-8', newline='') as f:
            writer = csv.DictWriter(f, rows[0].keys(), delimiter='\t', lineterminator='\n')
            writer.writeheader()
            writer.writerows(rows)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('data', 'source', 'output'):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    generate(args.data, args.source, args.output)
