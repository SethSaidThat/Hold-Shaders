# SPDX-License-Identifier: GPL-3.0-or-later
"""Remeasure Candlehearth Hall, Hjerim and the Bards College grids.

Supply the stock Data directory, four tables from the Winking Skeever
checkpoint and a separate output directory.
"""
import argparse
import csv
import tempfile
from collections import defaultdict
from pathlib import Path
import numpy as np
import WindowShelter as shelter
import WindowSun as sun
from RemeasureHoldWindows import KEY, TABLES, key, require, runtime_key, validate_apertures
from HjerimBanks import update as hjerim
from CollegeGrids import update as college


def candlehearth(rooms, street):
    def small(r):
        return r['cell'] == '00016789' and r['ref'] == '00054AB4'
    for side in (1., -1.):
        inside = [r for r in rooms if small(r) and float(r['w']) < 17. and float(r['ny'])*side > .99]
        outside = [r for r in street if small(r) and float(r['W']) < 17. and float(r['NX'])*side > .99]
        require(len(inside) == len(outside) == 12, 'Unexpected Candlehearth light count')
        # Facing the street rotates the wall a quarter turn. X in the room
        # increases as Y decreases on the facade. Keep the table indices.
        by_room = {key(r): r for r in outside}
        panes = sorted(inside, key=lambda r: float(r['x']))
        frames = sorted((r.copy() for r in outside), key=lambda r: -float(r['Y']))
        for room, frame in zip(panes, frames, strict=True):
            require(room['base'] == '00054AB3' and frame['base'] == '00037E42' and
                    abs(float(room['w']) - float(frame['W'])) < .01 and
                    abs(float(room['h']) - float(frame['H'])) < .01, 'Unexpected Candlehearth mesh')
            row = by_room[key(room)]
            row.update({k: v for k, v in frame.items() if k not in KEY})
            room.update({k: row[k] for k in ('X', 'Y', 'Z', 'NX', 'NY')})
            room['scale'] = '1.0000000'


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
        # The College's inside dimensions describe one light in a leaded
        # grid. Sample each light separately even for the street anchor.
        if (r['base'] in ('0006ABB2', '0006AD33', '0006D7CF')
                or (r['cell'] == '00016778' and r['ref'] in ('000813FD', '000813FE'))):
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
    for update in (candlehearth, hjerim, college):
        update(rooms, street)
    exposure(data, tables, previous, faces)
    ids = set(map(runtime_key, rooms))
    require(len(ids) == len(rooms) and set(map(runtime_key, street)) <= ids and
            all(len(tables[t]) == len(ids) and set(map(runtime_key, tables[t])) == ids
                for t in ('Shelter', 'Sun')), 'Inconsistent window keys')
    output.mkdir(parents=True, exist_ok=True)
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
