# SPDX-License-Identifier: GPL-3.0-or-later
"""Add paired Solitude windows to the existing Windows NG tables.

Supply the original game Data, the previous table directory and a new output
directory. Run with the accompanying window tools, PyNifly and embreex.
"""
import argparse
from collections import defaultdict
import csv
import io
from pathlib import Path
import tempfile

import numpy as np
import FindWindows as F
import WindowShelter as rain
import WindowSun as sun
from WindowExterior import street_access
from RemeasureHoldWindows import (TABLES, KEY, key, runtime_key, require, fid,
                                  values, placement, validate_apertures)

# Interior reference, entrance, shell, original facade glass center, view scale.
# Use one anchor per opening. The interior and exterior levels differ in height.
SITES = (
    (0x624B8, 0x16A78, 0x493B5, (-63346.089, 105315.070, -8055.761), .80),
    (0xD5DA5, 0x16A78, 0x493B5, (-63531.810, 105142.721, -8056.636), .80),
    (0xD9888, 0x5D9C2, 0x37F12, (-53345.467, 103956.931, -8251.000), .90),
    (0x5F019, 0x16ADA, 0x90E57, (-54554.621, 102869.401, -8620.000), .65),
    (0xDAD44, 0x16A9A, 0x37F14, (-56842.814, 105257.105, -8475.868), .85),
    (0xB3821, 0x70BD3, 0xB11B2, (-75656.542, 97275.328, -11248.720), 1.25),
    (0xB36FB, 0x16462, 0xB11AE, (-75649.117, 96294.285, -11283.472), 1.25),
    (0x5F106, 0x5D8BB, 0x37F10, (-55266.921, 105783.030, -8288.713), .65),
)

# Existing clear glass profiles. Offsets are in the placed wall's local space.
# Only the rectangular panes use the full height of their inner frame.
ROOMS = {
    0x57033: (0., 156.85, 135.68, 35.52, 65.96),
    0x5D757: (0., 142.85, 113.104, 33.3999, 44.20868),
    0x5B38A: (-.08726, 158.85, 102.62246, 39.26850, 73.91866),
    0x5B395: (-.08732, 154.85, 102.62247, 39.26842, 73.91862),
    0x63E2F: (0., 141.85, 129.5, 37., 61.),
    0x63E40: (0., 141.85, 129.5, 37., 61.),
}


def additions(buildings):
    world = buildings.world
    rows = {name: [] for name in TABLES}
    groups, apertures = defaultdict(list), {}
    for ref, entrance, owner, center, scale in SITES:
        room, door, shell = (world.refs[i] for i in (ref, entrance, owner))
        link = world.refs[door.link]
        require(door.cell == room.cell and not room.world and shell.world == link.world != 0
                and link.link == entrance and not any(r.modded or r.initially_disabled
                for r in (room, door, shell, link)), 'Unexpected entrance or wall ' + fid(ref))
        require(room.scale == 1. and abs(room.angles[0])+abs(room.angles[1]) < .0001,
                'Unexpected wall tilt ' + fid(ref))
        x, y, z, width, height = ROOMS[room.base]
        rotate = F.rotation(*room.angles)
        p = room.xyz + rotate @ [x, y, z]
        n = rotate[:, 1]
        model = world.meshes[shell.base]
        panels = [q for q in F.placed(buildings.glass(model), shell) if np.linalg.norm(q.center-center) < .03]
        require(len(panels) == 1, 'Missing original facade window ' + fid(owner))
        q = panels[0]
        yaw, flags = F.bearing(door, link)
        require(not flags and (F.rotation(0., 0., yaw) @ n) @ q.normal > .999, 'Different wall orientation ' + fid(ref))
        if room.base in (0x63E2F, 0x63E40):
            w, h, dz = q.w - 5., q.h - 6., 0.
        else:
            w, h, dz = .74*q.w, .68*q.h, -.06*q.h
        face = q.center + [0., 0., dz]
        local = buildings.local(model)[0]
        structure = local @ F.rotation(*shell.angles).T * shell.scale + shell.xyz
        reason = street_access(structure, face, q.normal, w, h, .90)
        require(reason == 'open', 'Obstructed exterior ' + fid(ref))
        print(fid(ref), fid(shell.base), *np.round(p, 3), *np.round((w, h, dz), 3), reason, flush=True)
        r = dict(cell=fid(room.cell), ref=fid(ref), base=fid(room.base), door=fid(entrance),
                 linked=fid(link.fid), editor=world.cells[room.cell], status='candidate', material='clear')
        r.update(values('x y z nx ny w h', (*p, *n[:2], width, height)))
        r.update(values('X Y Z NX NY scale', (*q.center, *q.normal[:2], scale)))
        r.update(placement('ref', room))
        tag = key(r)
        ext = dict(zip(KEY, tag))
        ext.update(world=fid(shell.world), shell=fid(owner), base=fid(shell.base),
                   style='clear', status='candidate', reason=reason, u0='0.0000000', u1='1.0000000')
        ext.update(values('X Y Z NX NY W H bias', (*face, *q.normal[:2], w, h, .90)))
        ext.update(placement('shell', shell))
        apertures[tag] = face, q.normal, w, h, fid(owner)
        rows['Windows'].append(r)
        rows['Exterior'].append(ext)
        groups[owner].append(r)

    buildings.fits = {k: {'exteriorRef': v[-1]} for k, v in apertures.items()}
    buildings.aperture = lambda row: apertures[key(row)]
    for bank in groups.values():
        roof = buildings.nearby(bank)
        lo, hi = roof.min(axis=1), roof.max(axis=1)
        scene, meshes, origin = sun.geometry(buildings, bank)
        for row in bank:
            opening = apertures[key(row)]
            cover = rain.measure(roof, lo, hi, opening)
            sky = sun.visibility(scene, origin, opening, row['material'])
            require(cover[-1] == opening[-1] and len(sky) == len(sun.SKY), 'Invalid exposure data')
            tag = dict(zip(KEY, key(row)))
            rows['Shelter'].append(dict(tag, **dict(zip(rain.HEADER[5:], cover, strict=True))))
            rows['Sun'].append(dict(tag, visibility=sky))
        del scene, meshes
    require(not buildings.missing, f'Missing meshes {buildings.missing}')
    return rows


def generate(data, source, output):
    require(source.resolve() != output.resolve(), 'Choose a separate output directory')
    output.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as scratch:
        buildings = rain.Buildings(data.resolve(), Path(scratch))
        buildings.archive.roots.clear()
        with np.errstate(invalid='ignore', divide='ignore'):
            extra = additions(buildings)
    pending = {}
    for name in TABLES:
        raw = (source / (name+'.tsv')).read_bytes()
        require(raw.endswith(b'\n'), 'Unterminated table ' + name)
        reader = csv.DictReader(io.StringIO(raw.decode('utf-8-sig')), delimiter='\t')
        existing = list(reader)
        old = {runtime_key(r) for r in existing}
        new = {runtime_key(r) for r in extra[name]}
        require(len(new) == len(SITES) and not old & new, 'Duplicate key in ' + name)
        require(list(map(key, extra[name])) == list(map(key, extra['Windows'])), 'Window order changed')
        if name in ('Windows', 'Exterior'):
            validate_apertures(existing, extra[name], name == 'Exterior')
        dst = io.StringIO()
        writer = csv.DictWriter(dst, reader.fieldnames, delimiter='\t', lineterminator='\n')
        writer.writerows(extra[name])
        pending[name] = raw + dst.getvalue().encode('ascii')
    for name, payload in pending.items():
        (output / (name+'.tsv')).write_bytes(payload)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ('data', 'source', 'output'):
        parser.add_argument(argument, type=Path)
    args = parser.parse_args()
    generate(args.data, args.source, args.output)
