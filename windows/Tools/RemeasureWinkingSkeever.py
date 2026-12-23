# SPDX-License-Identifier: GPL-3.0-or-later
"""Pair the Winking Skeever sashes and bake sunlight and shelter at each opening.

Run with the stock Skyrim Data directory, combined input maps from the upper
Bards College pass and a separate output directory. Requires the supplied survey
tools, PyNifly, NumPy, SciPy, lz4 and embreex.
"""
import argparse
import csv
from pathlib import Path
import tempfile

import numpy as np
import FindWindows as survey
import WindowShelter as shelter
import WindowSun as sun
from RemeasureHoldWindows import (KEY, TABLES, fid, key, placement, require,
                                  runtime_key, validate_apertures, values)
from WindowExterior import street_access


# Measured wall references and opening centres at the Winking Skeever.
# Keep the order of the sashes along each wall. On the lower floor
# the corresponding wall has no glass. Its nearest ground-level pair
# looks straight into the stone market base. Use the first clear pair
# facing the shops and the adjacent corner for the stairwell.
# Each row gives the room reference, base, outward normal, exterior
# centre in model coordinates and exterior normal in the same space.
PANES = (
    (0x60895, 0x609CC, ( 1, 0), ( 153.25,-389.05,371.66), ( 0,-1)),
    (0x608A0, 0x609CC, ( 1, 0), (-139.47,-389.05,371.66), ( 0,-1)),
    (0x608AF, 0x609CC, (-1, 0), (-299.35, 282.95,407.02), ( 0, 1)),
    (0x608F1, 0x609CC, ( 0,-1), (-371.35, 202.95,407.02), (-1, 0)),
    (0x60970, 0x609CC, ( 0,-1), (-371.35,  58.95,407.02), (-1, 0)),
    (0x62454, 0x609CC, ( 1, 0), ( 100.53,-389.05,371.66), ( 0,-1)),
    (0x6268D, 0x609CC, ( 0,-1), (-371.35, -85.05,407.02), (-1, 0)),
    (0x57041, 0x570AF, ( 1, 0), (-241.11, 368.28,371.65), (-1, 0)),
    (0x609AC, 0x570AF, ( 0,-1), (-237.11,-269.06,152.33), (-1, 0)),
    (0x71E42, 0x570AF, ( 1, 0), (-241.11, 437.61,371.65), (-1, 0)),
    (0x6079E, 0x6079A, ( 0, 1), (  14.89, 703.54,371.65), (-1, 0)),
)


def calculate(buildings, tables):
    world = buildings.world
    facade, door, street = (world.refs[i] for i in (0x493AB, 0x16A8A, 0x37F25))
    require(door.cell == 0x16A0E and street.world == facade.world == 0x37EDF and
            door.link == street.fid and street.link == door.fid and facade.scale == 1. and
            facade.base == 0x37F0B, 'Unexpected Winking Skeever entrance or facade')
    rotation = survey.rotation(*facade.angles)
    shell = buildings.local(world.meshes[facade.base])[0] @ rotation.T + facade.xyz
    openings, faces, sites = [], [], {}
    for ref, base, direction, local, normal in PANES:
        wall = world.refs[ref]
        require(wall.base == base and wall.scale == 1. and wall.cell == door.cell and
                not any(obj.modded or obj.initially_disabled for obj in (wall,facade,door,street)),
                'Unexpected reference at '+fid(ref))
        room_rotation = survey.rotation(*wall.angles)
        stair = base == 0x6079A
        require(np.allclose(room_rotation[:,1] * (-1 if stair else 1), (*direction,0.), atol=.0001),
                'Unexpected wall orientation at '+fid(ref))
        offset = (0.,-301.85,273.5) if stair else (0.,141.85,129.5)
        p = wall.xyz + room_rotation @ offset
        q = facade.xyz + rotation @ local
        outward = rotation @ (*normal,0.)
        width, height, bias = 28.416, 52.944, .9
        status = street_access(shell, q, outward, width, height, bias)
        require(status == 'open', 'Obstructed street opening at '+fid(ref))
        room = dict(cell=fid(wall.cell),door=fid(door.fid),linked=fid(street.fid),
                    ref=fid(ref),base=fid(base))
        room.update(values('x y z nx ny w h',(*p,*direction,37.,61.)))
        room.update(values('X Y Z NX NY scale',(*q,*outward[:2],.8)))
        room.update(status='candidate',material='clear',editor='SolitudeWinkingSkeever')
        room.update(placement('ref',wall))
        face = dict(zip(KEY,key(room),strict=True))
        face.update(world=fid(facade.world),shell=fid(facade.fid),base=fid(facade.base))
        face.update(values('X Y Z NX NY W H bias',(*q,*outward[:2],width,height,bias)))
        face.update(style='clear',status='candidate',reason=status)
        face.update(placement('shell',facade))
        face.update(values('u0 u1',(0.,1.)))
        sites[key(room)] = (q,outward,width,height,fid(facade.fid))
        openings.append(room)
        faces.append(face)

    validate_apertures(tables['Windows'],openings,False)
    validate_apertures(tables['Exterior'],faces,True)
    buildings.fits = {k:{'exteriorRef':v[-1]} for k,v in sites.items()}
    buildings.aperture = lambda r:sites[key(r)]
    roof = buildings.nearby(openings)
    lo, hi = roof.min(axis=1), roof.max(axis=1)
    scene, meshes, origin = sun.geometry(buildings,openings)
    for room in openings:
        site = sites[key(room)]
        weather = shelter.measure(roof,lo,hi,site)
        lighting = sun.visibility(scene,origin,site,'clear')
        require(weather[-1] == site[-1] and len(lighting) == len(sun.SKY),'Invalid weather data')
        fields = dict(zip(KEY,key(room),strict=True))
        tables['Sun'].append(dict(fields,visibility=lighting))
        tables['Shelter'].append(dict(fields,**dict(zip(shelter.HEADER[5:],weather,strict=True))))
    require(not buildings.missing, f'Missing meshes {buildings.missing}')
    tables['Windows'].extend(openings)
    tables['Exterior'].extend(faces)


def generate(data, source, output):
    require(source.resolve()!=output.resolve(),'Use separate map directories')
    tables = {}
    for name in TABLES:
        with (source/(name+'.tsv')).open(encoding='utf-8-sig',newline='') as stream:
            tables[name] = list(csv.DictReader(stream,delimiter='\t'))
    with tempfile.TemporaryDirectory() as work, np.errstate(invalid='ignore',divide='ignore'):
        buildings = shelter.Buildings(data,Path(work))
        buildings.archive.roots.clear()
        calculate(buildings,tables)
    ids = [runtime_key(r) for r in tables['Windows']]
    require(len(ids)==len(set(ids)) and all(len(tables[k])==len(ids) and
            set(map(runtime_key,tables[k]))==set(ids) for k in ('Sun','Shelter')),
            'Inconsistent window or exposure keys')
    output.mkdir(parents=True,exist_ok=True)
    for name, rows in tables.items():
        with (output/(name+'.tsv')).open('w',encoding='utf-8',newline='') as stream:
            writer=csv.DictWriter(stream,rows[0].keys(),delimiter='\t',lineterminator='\n')
            writer.writeheader()
            writer.writerows(rows)


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for arg in ('data','source','output'):
        parser.add_argument(arg,type=Path)
    args=parser.parse_args()
    generate(args.data,args.source,args.output)
