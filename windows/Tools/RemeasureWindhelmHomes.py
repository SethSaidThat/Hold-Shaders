# SPDX-License-Identifier: GPL-3.0-or-later
"""Fit the Windhelm house windows and resample weather at the actual openings.

Run with the other window tools, PyNifly and embreex. Supply Skyrim's Data
directory, a directory with the previous four maps and a separate destination.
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
from WindowExterior import street_access, trace


# Interior ref, previous glass center if present, new center, exterior glass
# center, outer dimensions. A missing size keeps the view one-way.
NORTH = (0., 1., 0.)
WEST = (-1., 0., 0.)
BANKS = (
    (0x5DA33, WEST, .70, (
        (0x815C0, None, (-2874.84991, -3456.42825, 1337.2673762), (130810.706,42280.100,-11782.66), (53.54,46.91)),
    )),
    (0x1ECFB, NORTH, .83, (
        (0x813CE, 2815.572, (2815.57175,-325.15009,57.2673763), (129928.080,42343.375,-11738.654), (53.4,68.58)),
        (0x813CD, None, (3071.57175,-325.15009,57.2673763), (130148.195,42343.375,-11738.654), (53.4,68.58)),
    )),
    # Three interior panes face a two-pane dormer on each side of the
    # corner. Match the recessed outside light to the middle inside one
    # so the alley sightline clears the timber upright. The third view
    # starts beyond the return instead of inside the roof.
    (0x1ECFB, NORTH, 1.55, (
        (0x81401, None, (2008.135,-1336.635,608.852), (129600.325,41833.259,-11227.867), (41.21,70.97)),
        (0x81401, None, (2047.487,-1336.63,608.876), (129664.283,41833.259,-11227.693), (40.20,70.70)),
        (0x81401, 2088.624, (2088.624,-1336.63,608.778), (129728.0,41984.,-11227.85), None),
    )),

    # Where the shell has no corresponding cutout, place the sightline
    # outside its roofline without making an opening in a solid wall.
    (0x1ECFB, NORTH, .75, (
        (0x8140B,None,(2520.135,-1336.635,608.852),(129921.101,42346.,-11227.867),None),
        (0x8140B,None,(2559.487,-1336.63,608.876),(129950.615,42346.,-11227.849),None),
        (0x8140B,None,(2600.624,-1336.63,608.778),(129981.468,42346.,-11227.923),None),
    )),
    (0x1ECFB, WEST, .75, (
        (0x81409,None,(2680.635,-1255.865,608.852),(129170.,41432.371,-11227.867),None),
        (0x81409,None,(2680.630,-1216.513,608.876),(129170.,41461.885,-11227.849),None),
        (0x81409,None,(2680.630,-1175.376,608.778),(129170.,41492.738,-11227.923),None),
    )),
    (0x5DA33, (0.,-1.,0.), .70, (
        (0x8160F,-1768.624,(-1768.624,-3463.370,1888.778),(131790.991,41978.,-11397.217),None),
        (0x8160F,None,(-1727.487,-3463.370,1888.876),(131819.787,41978.,-11397.148),None),
        (0x8160F,None,(-1688.135,-3463.365,1888.852),(131847.333,41978.,-11397.165),None),
    )),
    (0x1ECFB, WEST, 1.55, (
        (0x81405, -663.376, (2680.63028,-663.37597,608.77798), (129684.382,41917.316,-11227.867), (41.21,70.97)),
        (0x81405, -704.513, (2680.63028,-704.51260,608.87604), (129684.382,41853.358,-11227.693), (40.20,70.70)),
        (0x81405, None, (2680.63028,-743.86507,608.85249), (129509.,41811.,-11227.85), None),
    )),
    (0x5DA38, WEST, .706, (
        (0x7EF48, -3284.763, (-771.43762,-3284.76307,691.03075), (131699.446,39597.087,-11713.500), (18.21,33.68)),
        (0x7EF48, -3325.9, (-771.43762,-3325.89970,691.1288), (131699.446,39569.273,-11713.492), (19.34,33.67)),
        (0x7EF48, None, (-771.43762,-3365.2522,691.10527), (131699.446,39540.222,-11713.575), (18.21,33.79)),
    )),
)


def corner_access(triangles, point, n, width, height):
    # The opposite arm of Hjerim's roof sits across these two panes.
    # Cast toward the accessible diagonal at the inside corner.
    side = np.array([n[1], -n[0], 0.])
    samples = np.array([point + n*.85 + side*x*width + [0.,0.,z*height]
                        for x in (-.32,0.,.32) for z in (-.3,0.,.3)])
    eye = point + n*68. + ([-36.,0.,0.] if n[1] else [0.,36.,0.])
    result = trace(triangles,samples,eye-samples)
    return (result>1.).sum()>=7 and result[4]>1.


def generate(data, source, output):
    require(source.resolve() != output.resolve(), 'Use separate map directories')
    tables = {}
    for name in TABLES:
        with (source / (name + '.tsv')).open(encoding='utf-8-sig', newline='') as f:
            tables[name] = list(csv.DictReader(f, delimiter='\t'))
    rooms, street = tables['Windows'], tables['Exterior']
    existing = {name: {key(r): i for i, r in enumerate(tables[name])} for name in ('Windows','Shelter','Sun')}
    changed, faces, sites = [], [], {}
    with tempfile.TemporaryDirectory() as work, np.errstate(invalid='ignore',divide='ignore'):
        buildings = shelter.Buildings(data,Path(work))
        buildings.archive.roots.clear()
        world = buildings.world
        for owner, outward, scale, rows in BANKS:
            shell = world.refs[owner]
            mesh = world.meshes[shell.base]
            structure = buildings.local(mesh)[0] @ survey.rotation(*shell.angles).T * shell.scale + shell.xyz
            normal = np.array(outward)
            sample = next(r for r in street if r['shell']==fid(owner))
            for ref, old, center, outside, size in rows:
                real = world.refs[ref]
                room = next(r for r in rooms if r['cell']==fid(real.cell))
                door = world.refs[int(room['door'],16)]
                link = world.refs[door.link]
                require(door.cell==real.cell and link.link==door.fid and shell.world==link.world
                        and not any(f.modded or f.initially_disabled for f in (shell, real, door, link)),
                        'Changed references at '+fid(ref))
                width, height = (76.695555,58.2482875) if real.base==0x7BAB9 else (26.3,45.6)
                require(real.base in (0x7BAB9,0x7904D,0x79040,0x79036), 'Unexpected wall model')
                prev = None
                if old is not None:
                    hits=[r for r in rooms if r['ref']==fid(ref) and abs(float(r['x' if outward[1] else 'y'])-old)<.02]
                    require(len(hits)==1 and hits[0]['status']=='outward', 'Unexpected prior pane')
                    prev=key(hits[0])
                row = dict(room, ref=fid(ref), base=fid(real.base), status='candidate' if size else 'outward', material='clear')
                row.update(values('x y z nx ny w h',(*center,*normal[:2],width,height)))
                row.update(values('X Y Z NX NY scale',(*outside,*normal[:2],scale)))
                row.update(placement('ref', real))
                tag = key(row)
                if size:
                    reason = street_access(structure, np.array(outside), normal, *size, .85)
                    recessed = ref in (0x81401,0x81405) and size==(40.20,70.70)
                    if recessed:
                        require(corner_access(structure, np.array(outside), normal, *size),
                                f'No corner sightline at {fid(ref)}')
                    else:
                        require(reason=='open',f'Obstructed exterior {fid(ref)} {reason}')
                    panel = dict(sample, **dict(zip(KEY,tag)), reason=reason, style='clear',status='candidate')
                    panel.update(values('X Y Z NX NY W H bias',(*outside,*normal[:2],*size,.85)))
                    panel.update(values('u0 u1',(0.,1.)))
                    faces.append(panel)
                changed.append((row,prev))
                sites[tag] = (np.array(outside),normal,*(size or (width*scale,height*scale)),fid(owner))
        buildings.fits = {k:{'exteriorRef':v[-1]} for k,v in sites.items()}
        buildings.aperture = lambda row:sites[key(row)]
        replaced = {prev for _,prev in changed if prev}
        validate_apertures([r for r in rooms if key(r) not in replaced],[r for r,_ in changed],False)
        validate_apertures(street,faces,True)
        for shell in sorted({s[-1] for s in sites.values()}):
            group=[(r,p) for r,p in changed if sites[key(r)][-1]==shell]
            bank=[r for r,p in group]
            roof = buildings.nearby(bank)
            lo,hi = roof.min(axis=1),roof.max(axis=1)
            scene, meshes, origin = sun.geometry(buildings,bank)
            for row,prev in group:
                opening = sites[key(row)]
                fields = dict(zip(KEY,key(row)))
                weather = shelter.measure(roof,lo,hi,opening)
                lighting = sun.visibility(scene,origin,opening,'clear')
                require(weather[-1]==shell and len(lighting)==len(sun.SKY),'Invalid weather data')
                for name, item in [('Windows',row),('Sun',dict(fields, visibility=lighting)),
                                   ('Shelter',dict(fields,**dict(zip(shelter.HEADER[5:],weather,strict=True))))]:
                    if prev:
                        tables[name][existing[name][prev]]=item
                    else:
                        tables[name].append(item)
            del scene, meshes
        require(not buildings.missing, f'Missing meshes {buildings.missing}')
        street.extend(faces)
    ids = [runtime_key(r) for r in rooms]
    require(len(ids)==len(set(ids)) and all(set(map(runtime_key,tables[k]))==set(ids) for k in ('Sun','Shelter')),
            'Inconsistent window or exposure keys')
    output.mkdir(parents=True, exist_ok=True)
    for name, rows in tables.items():
        with (output / (name+'.tsv')).open('w', encoding='utf-8',newline='') as f:
            writer=csv.DictWriter(f, rows[0].keys(), delimiter='\t',lineterminator='\n')
            writer.writeheader()
            writer.writerows(rows)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for arg in ('data','source','output'):
        parser.add_argument(arg, type=Path)
    args=parser.parse_args()
    generate(args.data,args.source,args.output)
