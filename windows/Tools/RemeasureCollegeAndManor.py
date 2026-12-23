# SPDX-License-Identifier: GPL-3.0-or-later
"""Fit the west gallery of the Bards College and Proudspire Manor and resample weather at the actual openings.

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
from WindowExterior import street_access



# The gallery's two inner lancets are 87.48 apart. The corresponding
# street arches are 112 apart. Match them in wall order, preserving the
# centre stone divider. The outer coordinates are local to SBardsCollege.
GALLERY = (
    # reference, room direction, outside axis, outside position, pair centre
    (0x6ACAC, (0,1), 0, 811.964, 52.),
    (0x6ACD7, (0,1), 0, 811.964,-252.),
    (0x6ACD0, (0,-1),0, -75.962, 52.),
    (0x6ACCE, (0,-1),0,-121.71,-252.),
    (0x6ACBA, (-1,0),1, 799.966,64.),
    (0x6ACD6, (-1,0),1, 799.966,672.),
)

# The attic and the middle floor have different numbers of lights.
# Leave the two blank walls uncut. Overhangs on two sides extend up to 32
# units beyond the adjacent facade at the height of the upper window.
DORMER=(70.4,111.19)
SASH=(33.4,50.498)
MANOR = (
    # Reference, new room position or None for existing glass, room normal,
    # exterior centre, size of opening if present, projection scale.
    (0x5F19D, (0.,-561.15,697.71889), (0,1), (-55409.301,105601.169,-7801.708), DORMER, 1.85),
    (0x5F19E, (126.85,-688.,697.71889), (1,0), (-55734.803,105542.995,-7801.709), DORMER, 1.85),
    (0x5F1A0, (-414.85,-688.,697.71889), (-1,0), (-55221.630,106056.166,-7801.707), DORMER, 1.85),
    (0x6FF13, None, (-1,0), (-55338.979,106173.515,-7801.707), DORMER, 1.85),
    (0x5F19B, (0.,-1102.85,697.71889), (0,-1), (-55973.5194,105817.5974,-7986.295), None,.65),
    (0x5F0E0, (718.85,-688.,401.104), (1,0), (-55688.6274,105469.3726,-7986.295), None,1.),
    (0xE2CC3, (-430.85,-688.,401.104), (-1,0), (-55233.443,106071.184,-7986.295), SASH,1.),
    (0x5F07F, None, (0,1), (-55264.153,105780.26,-7986.296), SASH,1.),
)


def openings(world, owner, rotation):
    if owner == 0x37F10:
        for ref, center, (dx,dy), outside, size, scale in MANOR:
            normal=np.array([dy-dx,-dx-dy,0.])/np.sqrt(2.)
            yield ref, center, (dx,dy), (33.39992,44.20870), outside, normal, size, scale
        return

    for ref, (dx,dy), axis, face, midpoint in GALLERY:
        obj = world.refs[ref]
        require(obj.base==0x6ABE0 and obj.scale==1., 'Unexpected gallery wall')
        for sign in (-1,1):
            # Wall order is reversed when increasing room X maps to
            # decreasing local Y on the facade.
            center=obj.xyz+np.array([dx*167.87-dy*43.74*sign,
                                     dy*167.87+dx*43.74*sign,139.18])
            local=np.zeros(3)
            local[axis]=face
            local[1-axis]=midpoint+56.*sign*(dy if not axis else dx)
            local[2]=263.755
            outside=world.refs[owner].xyz+rotation@local
            normal=rotation@np.array([dy,-dx,0.])
            yield ref,center,(dx,dy),(74.5,178.),outside,normal,(88.,151.51),1.07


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

        for owner,model,cell in [(0x3E710,0x37F0C,0x16A0C),(0x37F10,0x37F0F,0x16A06)]:
            shell=world.refs[owner]
            require(shell.base==model and shell.scale==1., 'Unexpected facade')
            rotation=survey.rotation(*shell.angles)
            structure=buildings.local(world.meshes[model])[0] @ rotation.T + shell.xyz
            for ref,center,direction,span,outside,normal,size,scale in openings(world,owner,rotation):
                real=world.refs[ref]
                require(real.cell==cell and real.base in (0x6ABE0,0x5D757,0x5D75E,0x5D797),f'Unexpected room {fid(ref)}')
                prev=None
                if center is None:
                    rows=[r for r in rooms if r['ref']==fid(ref)]
                    require(len(rows)==1 and rows[0]['status']=='outward','Expected an unpaired room light')
                    row=rows[0].copy()
                    prev=key(row)
                else:
                    room=next(r for r in rooms if r['cell']==fid(cell))
                    row=dict(room,ref=fid(ref),base=fid(real.base),material='clear')
                    row.update(values('x y z nx ny w h',(*center,*direction,*span)))
                    row.update(placement('ref',real))
                door=world.refs[int(row['door'],16)]
                link=world.refs[door.link]
                require(door.cell==cell and link.link==door.fid and fid(link.fid)==row['linked'] and
                        shell.world==link.world and not any(f.modded or f.initially_disabled
                        for f in (shell,real,door,link)), 'Changed references at '+fid(ref))
                row.update(values('X Y Z NX NY scale',(*outside,*normal[:2],scale)))
                row['status']='candidate' if size else 'outward'
                tag=key(row)
                if size:
                    reason=street_access(structure,np.array(outside),normal,*size,.85)
                    require(reason=='open',f'Obstructed exterior {fid(ref)} {reason} {outside}')
                    panel=dict(zip(KEY,tag))
                    panel.update(world=fid(shell.world),shell=fid(owner),base=fid(model))
                    panel.update(values('X Y Z NX NY W H bias',(*outside,*normal[:2],*size,.85)))
                    panel.update(style='clear',status='candidate')
                    panel.update(placement('shell',shell))
                    panel.update(values('u0 u1',(0.,1.)))
                    panel.update(reason=reason)
                    faces.append(panel)
                changed.append((row,prev))
                sites[tag]=(np.array(outside),normal,*(size or tuple(d*scale for d in span)),fid(owner))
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
