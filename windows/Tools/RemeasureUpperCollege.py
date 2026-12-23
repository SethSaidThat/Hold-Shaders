# SPDX-License-Identifier: GPL-3.0-or-later
"""Pair the upper Bards College arches and bake sunlight and shelter for each view.

Run with the stock Skyrim Data directory, combined input maps from the west
gallery pass and a separate output directory. Requires the supplied survey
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


# Wall reference, room normal, exterior plane and distance along the wall.
# Both coordinate systems are in game units. The exterior points are local
# to SBardsCollege. Map each wing in wall order. The upper end windows are
# farther apart than their counterparts indoors.
WALLS = (
    (0x6ABE9, (0,-1), -73.965, 660.),
    (0x6ABF6, (0,-1), -73.965, 356.),
    (0x6ABF8, (1, 0), -693.966, 64.),
    (0x6ABFC, (1, 0), -693.966, 672.),
    (0x6AC1C, (0, 1), 809.965, 356.),
    (0x6AC20, (0, 1), 809.965, 660.),
    (0x6AD04, (0,-1), -119.710, -252.),
    (0x6AD05, (0,-1), -73.965, -556.),
)


def calculate(buildings, tables):
    world = buildings.world
    facade, door, street = (world.refs[i] for i in (0x3E710, 0x16AAA, 0x37F41))
    require(door.cell == 0x16A0C and street.world == facade.world == 0x37EDF and
            door.link == street.fid and street.link == door.fid and facade.scale == 1. and
            facade.base == 0x37F0C, 'Unexpected Bards College entrance or facade')
    rotation = survey.rotation(*facade.angles)
    shell = buildings.local(world.meshes[facade.base])[0] @ rotation.T + facade.xyz
    openings, faces, sites = [], [], {}
    for ref, (dx,dy), plane, middle in WALLS:
        wall = world.refs[ref]
        require(wall.base == 0x6ABE0 and wall.scale == 1. and wall.cell == door.cell and
                not any(obj.modded or obj.initially_disabled for obj in (wall,facade,door,street)),
                'Unexpected reference at '+fid(ref))
        require(np.allclose(survey.rotation(*wall.angles)[:,0], (dx,dy,0.), atol=.0001),
                'Unexpected wall rotation at '+fid(ref))
        axis = 1 if dx else 0
        outward = rotation @ np.array([dy,-dx,0.])
        for sign in (-1,1):
            # Behind the carved bars, in front of the original flat pane.
            p = wall.xyz + [dx*167.87-dy*43.74*sign,dy*167.87+dx*43.74*sign,139.18]
            local = np.array([0.,0.,598.])
            local[axis] = plane
            local[1-axis] = middle + 54.*sign*(dx if axis else dy)
            q = facade.xyz + rotation @ local
            status = street_access(shell, q, outward, 92.,220.,.85)
            require(status == 'open', f'Obstructed upper glass at {fid(ref)} {sign} {status}')
            room = dict(cell=fid(wall.cell),door=fid(door.fid),linked=fid(street.fid),
                        ref=fid(ref),base=fid(wall.base))
            room.update(values('x y z nx ny w h',(*p,dx,dy,74.5,178.)))
            room.update(values('X Y Z NX NY scale',(*q,*outward[:2],108./87.48)))
            room.update(status='candidate',material='clear',editor='SolitudeBardsCollege')
            room.update(placement('ref',wall))
            face = dict(zip(KEY,key(room),strict=True))
            face.update(world=fid(facade.world),shell=fid(facade.fid),base=fid(facade.base))
            face.update(values('X Y Z NX NY W H bias',(*q,*outward[:2],92.,220.,.85)))
            face.update(style='clear',status='candidate',reason=status)
            face.update(placement('shell',facade))
            face.update(values('u0 u1',(0.,1.)))
            sites[key(room)] = (q,outward,92.,220.,fid(facade.fid))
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
