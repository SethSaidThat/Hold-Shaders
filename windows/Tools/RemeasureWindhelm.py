# SPDX-License-Identifier: GPL-3.0-or-later
"""Add the two end walls and transom at Candlehearth and the roof lights at the White Phial.

Run alongside WindowSun and WindowShelter with PyNifly on the Python path.
The three arguments are the Skyrim Data directory, prior tables and a new output directory.
"""
import argparse
import csv
import tempfile
from pathlib import Path

import numpy as np
import WindowShelter as weather
import WindowSun as sun


def check(condition, message):
    if not condition:
        raise ValueError(message)


def point(row, columns="xyz"):
    return np.array([float(row[name]) for name in columns])


def assign(row, columns, values):
    row.update({field: f"{number:.7f}" for field, number in zip(columns, values, strict=True)})


def key(row):
    return tuple(row[field] for field in weather.KEY)



# Centers are in cell space. Quarter lights are recorded by their curved
# edge, so the opening can stop at the actual stone divider on each bank.
# Room face · width · offset along the room screen · street face
END_WALLS = (
    ((-987.934,-3597.958,483.956), 142.2, -.46, (135062.955,38084.631,-11880.949)),
    ((-987.934,-3788.732,483.956), 148.9, .42, (134880.381,38084.631,-11880.949)),
    ((-976.238,-3643.129,744.046), 65.0, -7.24, (135021.632,38097.685,-11643.017)),
    ((829.099,-3599.238,483.956), 142.4, 1.63, (135060.442,36676.978,-11880.949)),
    ((-976.238,-3746.874,744.046), 71.6, 3.94, (134921.703,38097.685,-11643.017)),
    ((829.099,-3787.520,483.956), 149.0, -1.54, (134882.891,36676.978,-11880.949)),
    ((817.403,-3643.129,744.046), 64.8, 7.34, (135019.120,36663.924,-11643.017)),
    ((817.403,-3743.517,744.046), 71.2, -7.50, (134924.213,36663.924,-11643.017)),
)
TRANSOM = (
    ((133.653,-3400.974,585.363), (135280.670,37233.968,-11961.479)),
    ((178.948,-3400.974,585.660), (135280.670,37188.674,-11961.776)),
    ((224.242,-3400.974,585.957), (135280.670,37143.380,-11962.073)),
)
# The room has two triplets but one ends around a street corner. Preserve
# the existing room-only light and share the last street opening only once.
# Set the unpaired view beyond the end post so it sees the same courtyard.
SHOP = (
    ('0007D1BE', (1495.376,-5192.090,736.778), (130964.283,36706.162,-11874.997), True),
    ('0007D1BE', (1536.512,-5192.090,736.876), (131003.531,36706.162,-11874.903), True),
    ('0007D1BE', (1575.865,-5192.085,736.852), (131041.075,36706.156,-11874.925), True),
    ('0007D283', (1917.900,-5380.158,755.129), (131184.393,36610.679,-11874.925), False),
    ('0007D283', (1957.252,-5380.153,755.105), (131221.934,36706.156,-11874.925), True),
)


def lights(rooms, street, hall):
    cell, shell = ('00016789', '000383AA') if hall else ('0001678C','00038452')
    sources = [r for r in rooms if r['cell']==cell]
    panels = [r for r in street if r['shell']==shell]
    check((len(sources), len(panels)) == ((24,24) if hall else (13,6)), 'Unexpected Windhelm inputs')
    added = []

    def add(ref, position, normal, size, outside, face, street_size, scale, paired=True):
        row = dict(sources[0], ref=ref, status='candidate' if paired else 'outward')
        if ref=='0007D1BE':
            row.update(base='0007904D', ref_x='1535.999755859', ref_y='-5056.000000000', ref_z='320.000000000', ref_rz='3.141592741')
        elif ref=='0007D283':
            row.update(base='00079040', ref_x='1920.000000000', ref_y='-5184.000000000', ref_z='320.000000000', ref_rz='1.570796371')
        elif ref=='0007D1C6':
            row.update(base='0007BB66', ref_x='1920.000244141', ref_y='-4651.525878906', ref_z='320.000000000', ref_rz='4.712388992')
        center=np.array(position)-.72*np.r_[normal,0.]
        check(all(np.linalg.norm(point(r)-center)>10 for r in rooms if r['cell']==cell),'Duplicate light')
        assign(row,'xyz',center)
        assign(row,['nx','ny','w','h'],[*normal,*size])
        assign(row,'XYZ',outside)
        assign(row,['NX','NY','scale'],[*face,scale])
        rooms.append(row)
        added.append(row)
        if paired:
            panel=dict(panels[0], **dict(zip(weather.KEY,key(row))))
            assign(panel,'XYZ',outside)
            assign(panel,['NX','NY','W','H','bias'],[*face,*street_size,.85])
            check(all(np.linalg.norm(point(r,'XYZ')-outside)>10 for r in street if r['shell']==shell),'Duplicate exterior')
            street.append(panel)

    if hall:
        for position,width,offset,outside in END_WALLS:
            side=1. if position[0]>0 else -1.
            center=np.array(position)+[0.,side*offset,0.]
            upper=position[2]>650
            size=(width,103. if upper else 174.)
            upper_size=(72.34,93.72)
            lower_size=(130.14,159.14)
            add('00054AB4',center,(side,0.),size,outside,(0.,-side),upper_size if upper else lower_size,.9148)
        for position,outside in TRANSOM:
            add('00054AB4',position,(0.,1.),(35.1,37.5),outside,(1.,0.),(35.1,37.5),1.)
    else:
        add('0007D1C6',(1920.215,-4542.652,747.043),(0.,1.),(24.94,48.55),
            (130994.123,37286.233,-11701.061),(0.,1.),(23.74,55.21),.96)
        for ref,position,outside,paired in SHOP:
            add(ref,position,(0.,-1.),(26.3,45.6),outside,(0.,-1.),(25.09,43.8),.954,paired)
    return added


def generate(data, source, output):
    check(source.resolve() != output.resolve(), 'Use a separate output directory')
    tables = {}
    for name in ('Windows', 'Exterior', 'Sun', 'Shelter'):
        with (source / (name+'.tsv')).open(encoding='utf-8-sig', newline='') as f:
            tables[name] = list(csv.DictReader(f, delimiter='\t'))
    rooms, street = tables['Windows'], tables['Exterior']
    groups = [lights(rooms, street, hall) for hall in [True,False]]
    faces = {key(r): r for r in street}
    with tempfile.TemporaryDirectory() as scratch:
        buildings = weather.Buildings(data, Path(scratch))
        buildings.archive.roots = []
        for rows, shell in zip(groups, ['000383AA','00038452'], strict=True):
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
