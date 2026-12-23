# SPDX-License-Identifier: GPL-3.0-or-later
"""Recover the omitted Goldenglow lights and align the lower facade.

Supply Skyrim Data, the previous generated tables, and a different output directory.
Run alongside WindowSun and WindowShelter with PyNifly on the Python path.
"""
import argparse
import csv
import tempfile
from pathlib import Path

import numpy as np
import WindowShelter as weather
import WindowSun as sun
from WindowExterior import street_access


def check(condition, message):
    if not condition:
        raise ValueError(message)


def point(row, columns="xyz"):
    return np.array([float(row[name]) for name in columns])


def assign(row, columns, values):
    row.update({field: f"{number:.7f}" for field, number in zip(columns, values, strict=True)})


def key(row):
    return tuple(row[field] for field in weather.KEY)


def estate(buildings, rooms, street):
    cell = '000161FF'
    owner = '000B3FC5'
    shell = buildings.world.refs[int(owner, 16)]
    check(not shell.modded and shell.base == 0xB3FC4, 'Unexpected Goldenglow exterior')
    existing = [r for r in rooms if r['cell'] == cell]
    faces = [r for r in street if r['shell'] == owner]
    check(len(existing) == 28 and len(faces) == 16, 'Unexpected Goldenglow map')
    wall = next(r for r in existing if r['ref'] == '000A1A99')
    sample = faces[0]
    shell_model = buildings.world.meshes[shell.base]
    shell_rot = weather.rotation(*point(sample, ('shell_rx', 'shell_ry', 'shell_rz')))
    check(np.linalg.norm(shell.xyz - point(sample, ('shell_x','shell_y','shell_z'))) < .01,
          'The original shell moved')
    mesh = buildings.local(shell_model)[0] @ shell_rot.T + shell.xyz
    # Two sheets are one unit apart. Use the outer sheet. Within a bay, sort by
    # sill height and tangent, independent of the triangle order in the meshes.
    windows = buildings.glass(shell_model)
    inside = buildings.glass(buildings.world.meshes[0x96F9E])
    check(len(inside) == 4, 'Expected a four-light wall')
    added = []
    # Wall reference, world axis in the unrotated shell, local bay centre.
    for ref, normal, center in [
        ('000A1A99', (0,-1,0), (128,-493,128)),
        ('000A1A9B', (0,-1,0), (640,19,128)),
        ('000A1A9D', (0,-1,0), (1152,19,128)),
        ('000A1AA0', (1,0,0), (1261,128,128)),
        ('000A1AA7', (0,1,0), (640,1005,128)),
        ('000A1AA8', (0,1,0), (896,1005,128)),
    ]:
        piece = buildings.world.refs[int(ref,16)]
        check(piece.base == 0x96F9E and piece.cell == int(cell,16) and not piece.modded,
              'Different Goldenglow wall')
        along = np.array([-normal[1],normal[0],0])
        outer = [p for p in windows if np.linalg.norm(p.center-center) < 30
                 and abs((p.center-center) @ normal) < .02 and p.normal @ normal > .999]
        check(len(outer) == 4, 'Unrecognized bay at '+ref)
        rot = weather.rotation(*piece.angles)
        bay = [r for r in existing if r['ref'] == ref]
        if bay:
            check(len(bay) == 4 and all(r['status']=='outward' for r in bay), 'Already mapped')
        else:
            for p in inside:
                check((-rot @ p.normal) @ normal > .999, 'Mismatched interior normal')
                row = dict(wall, ref=ref)
                for suffix, value in zip(('x','y','z','rx','ry','rz'), (*piece.xyz,*piece.angles), strict=True):
                    row['ref_'+suffix] = f'{value:.9f}'
                assign(row, 'xyz', piece.xyz + rot @ p.center - np.array(normal)*1.15)
                assign(row, ('nx','ny'), normal[:2])
                assign(row, 'wh', [p.w-5.,p.h-5.])
                bay.append(row)
                rooms.append(row)
        outer.sort(key=lambda p:(round(p.center[2]),p.center@along))
        bay.sort(key=lambda r:(round(float(r['z'])),point(r)@along))
        for row, glass in zip(bay, outer, strict=True):
            xyz = shell.xyz + shell_rot @ glass.center
            n = shell_rot @ normal
            width, height = glass.w-3.3,glass.h-3.3
            check(street_access(mesh, xyz, n, width, height, .9) == 'open', 'Blocked bay '+ref)
            check(all(np.linalg.norm(xyz - point(r,'XYZ')) > 10 for r in street if r['shell']==owner),
                  'Another window already occupies that light')
            row.update(status='candidate',scale='1.0000000')
            panel = dict(sample, **{k:row[k] for k in weather.KEY})
            for side in (row,panel):
                assign(side,'XYZ',xyz)
                assign(side,('NX','NY'),n[:2])
            assign(panel,'WH',[width,height])
            street.append(panel)
            added.append(row)
    return added


def generate(data, source, output):
    check(source.resolve() != output.resolve(), 'Use a separate output directory')
    tables = {}
    for name in ('Windows', 'Exterior', 'Sun', 'Shelter'):
        with (source / (name+'.tsv')).open(encoding='utf-8-sig', newline='') as f:
            tables[name] = list(csv.DictReader(f, delimiter='\t'))
    rooms, street = tables['Windows'], tables['Exterior']
    with tempfile.TemporaryDirectory() as scratch:
        buildings = weather.Buildings(data, Path(scratch))
        buildings.archive.roots = []
        original_splits = len(street) - len(set(map(key, street)))
        groups = {'000B3FC5': estate(buildings, rooms, street)}
        faces = {key(r): r for r in street}
        check(len(street) - len(faces) == original_splits, 'Changed split-pane count')
        for shell, rows in groups.items():
            print(shell, rows[0]['editor'], len(rows), flush=True)
            for row in rows:
                ref = buildings.world.refs[int(row['ref'], 16)]
                check(not ref.modded and ref.cell == int(row['cell'], 16) and ref.base == int(row['base'], 16)
                      and np.linalg.norm(ref.xyz-point(row, ['ref_x','ref_y','ref_z'])) < .02, 'Unexpected roof or wall')
            roof = buildings.nearby(rows)
            lo, hi = roof.min(axis=1), roof.max(axis=1)
            scene, meshes, origin = sun.geometry(buildings, rows)
            check(meshes and not buildings.missing, 'Missing building meshes')
            for row in rows:
                panel = faces.get(key(row))
                center = point(panel or row, 'XYZ')
                normal = np.r_[point(row, ['NX', 'NY']), 0.]
                size = point(panel, 'WH') if panel else point(row, 'wh') * float(row['scale'])
                opening = (center, normal, *size, shell)
                with np.errstate(invalid='ignore', divide='ignore'):
                    cover = weather.measure(roof, lo, hi, opening)
                mask = sun.visibility(scene, origin, opening, row['material'])
                check(len(mask) == len(sun.SKY), 'Invalid sunlight grid')
                for name, fields in [('Shelter', dict(zip(weather.HEADER[5:],cover,strict=True))),
                                     ('Sun', {'visibility':mask})]:
                    existing = next((r for r in tables[name] if key(r) == key(row)), None)
                    if existing is None:
                        tables[name].append({**dict(zip(weather.KEY,key(row))), **fields})
                    else:
                        existing.update(fields)
    output.mkdir(parents=True, exist_ok=True)
    for name, entries in tables.items():
        if name != 'Exterior':
            check(len(entries)==len(rooms) and set(map(key,entries))==set(map(key,rooms)), 'Unpaired weather data')
        with (output / (name+'.tsv')).open('w', newline='', encoding='utf8') as f:
            writer = csv.DictWriter(f, fieldnames=entries[0].keys(), delimiter='\t', lineterminator='\n')
            writer.writeheader()
            writer.writerows(entries)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ('data', 'source', 'output'):
        parser.add_argument(argument, type=Path)
    args = parser.parse_args()
    generate(args.data, args.source, args.output)
