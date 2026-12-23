# SPDX-License-Identifier: GPL-3.0-or-later
"""Fit three uncovered Thalmor Embassy windows to the original south facade.

Run with the other window tools, PyNifly and embreex. Supply the Skyrim Data
directory and separate input and output directories for the four tables.
"""
import argparse
import csv
import io
from pathlib import Path
import tempfile

import numpy as np
import FindWindows as survey
import WindowShelter as shelter
import WindowSun as sun
from WindowExterior import street_access
from RemeasureHoldWindows import (TABLES, KEY, key, runtime_key, require, fid,
                                  values, placement, validate_apertures)

CELL, DOOR, LINK, SHELL = 0x7C98B, 0x7C98F, 0x361EE, 0x7BC45

# Match the three lancets individually. The plaques above this bank use a
# window texture too, but have no physical opening in the stone.
# Interior reference, wall type, center on the original exterior mesh.
PAIRS = (
    (0x7CADB, 0x5B382, (-80652.497, 114346.693, -2158.277)),
    (0x7CB9E, 0x5B395, (-79456.438, 115023.986, -2158.279)),
    (0x7F346, 0x5D75D, (-80476.520, 114413.092, -2158.278)),
)

# Local glass position, outward direction and clear dimensions of each kit.
WALLS = {
    0x5B382: ((.5, -142.85, 102.52), (0., -1., 0.), (39.22, 73.44)),
    0x5B395: ((-.08732, 154.84997, 102.62247), (0., 1., 0.), (39.26842, 73.91862)),
    0x5D75D: ((-126.84993, 0., 121.71894), (-1., 0., 0.), (33.39991, 44.20869)),
}


def additions(buildings):
    world = buildings.world
    door, link, shell = (world.refs[i] for i in (DOOR, LINK, SHELL))
    yaw, flags = survey.bearing(door, link)
    require(not flags and door.cell == CELL and door.link == LINK and link.link == DOOR
            and shell.base == 0x7BC44 and shell.world == link.world == 0x3C
            and not any(r.modded or r.initially_disabled for r in (door, link, shell)),
            'Unexpected embassy entrance or facade')
    model = world.meshes[shell.base]
    panels = list(survey.placed(buildings.glass(model), shell))
    local = buildings.local(model)[0]
    structure = local @ survey.rotation(*shell.angles).T * shell.scale + shell.xyz
    rows = {name: [] for name in TABLES}
    openings = {}
    for ref, base, anchor in PAIRS:
        room = world.refs[ref]
        require(room.cell == CELL and room.base == base and room.scale == 1.
                and abs(room.angles[0]) + abs(room.angles[1]) < .0001
                and not (room.world or room.modded or room.initially_disabled),
                'Unexpected embassy wall ' + fid(ref))
        position, direction, size = WALLS[base]
        rotate = survey.rotation(*room.angles)
        center = room.xyz + rotate @ position
        normal = rotate @ direction
        matches = [p for p in panels if np.linalg.norm(p.center - anchor) < .03]
        require(len(matches) == 1, 'Missing embassy window ' + fid(ref))
        pane = matches[0]
        require(abs(pane.w - 38.4) < .02 and abs(pane.h - 77.86) < .02 and
                (survey.rotation(0., 0., yaw) @ normal) @ pane.normal > .999,
                'Unexpected embassy frame or direction ' + fid(ref))

        # Use the existing arched facade profile and measure weather at the
        # plane of the actual glazing rather than the interior camera.
        face = pane.center - [0., 0., .06 * pane.h]
        width, height = .74 * pane.w, .68 * pane.h
        reason = street_access(structure, face, pane.normal, width, height, .90)
        require(reason == 'open', 'Obstructed embassy exterior ' + fid(ref))
        row = dict(cell=fid(CELL), ref=fid(ref), base=fid(base), door=fid(DOOR),
                   linked=fid(LINK), editor=world.cells[CELL], status='candidate', material='clear')
        row.update(values('x y z nx ny w h', (*center, *normal[:2], *size)))
        row.update(values('X Y Z NX NY scale', (*pane.center, *pane.normal[:2], .65)))
        row.update(placement('ref', room))
        tag = key(row)
        exterior = dict(zip(KEY, tag))
        exterior.update(world=fid(shell.world), shell=fid(SHELL), base=fid(shell.base),
                        style='clear', status='candidate', reason=reason, u0='0.0000000', u1='1.0000000')
        exterior.update(values('X Y Z NX NY W H bias', (*face, *pane.normal[:2], width, height, .90)))
        exterior.update(placement('shell', shell))
        rows['Windows'].append(row)
        rows['Exterior'].append(exterior)
        openings[tag] = face, pane.normal, width, height, fid(SHELL)

    buildings.fits = {k: {'exteriorRef': v[-1]} for k, v in openings.items()}
    buildings.aperture = lambda row: openings[key(row)]
    roof = buildings.nearby(rows['Windows'])
    lo, hi = roof.min(axis=1), roof.max(axis=1)
    scene, meshes, origin = sun.geometry(buildings, rows['Windows'])
    for row in rows['Windows']:
        opening = openings[key(row)]
        cover = shelter.measure(roof, lo, hi, opening)
        sky = sun.visibility(scene, origin, opening, row['material'])
        require(cover[-1] == fid(SHELL) and len(sky) == len(sun.SKY), 'Invalid embassy exposure')
        fields = dict(zip(KEY, key(row)))
        rows['Shelter'].append(dict(fields, **dict(zip(shelter.HEADER[5:], cover, strict=True))))
        rows['Sun'].append(dict(fields, visibility=sky))
    require(not buildings.missing, f'Missing meshes {buildings.missing}')
    return rows


def generate(data, source, output):
    require(source.resolve() != output.resolve(), 'Choose a separate output directory')
    output.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as scratch:
        buildings = shelter.Buildings(data.resolve(), Path(scratch))
        buildings.archive.roots.clear()
        with np.errstate(invalid='ignore', divide='ignore'):
            extra = additions(buildings)
    pending = {}
    for name in TABLES:
        raw = (source / (name + '.tsv')).read_bytes()
        require(raw.endswith(b'\n'), 'Unterminated table ' + name)
        reader = csv.DictReader(io.StringIO(raw.decode('utf-8-sig')), delimiter='\t')
        existing = list(reader)
        old = {runtime_key(r) for r in existing}
        new = {runtime_key(r) for r in extra[name]}
        require(len(new) == len(PAIRS) and not old & new, 'Duplicate key in ' + name)
        require(list(map(key, extra[name])) == list(map(key, extra['Windows'])), 'Window order changed')
        if name in ('Windows', 'Exterior'):
            validate_apertures(existing, extra[name], name == 'Exterior')
        dst = io.StringIO()
        writer = csv.DictWriter(dst, reader.fieldnames, delimiter='\t', lineterminator='\n')
        writer.writerows(extra[name])
        pending[name] = raw + dst.getvalue().encode('ascii')
    for name, payload in pending.items():
        (output / (name + '.tsv')).write_bytes(payload)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ('data', 'source', 'output'):
        parser.add_argument(argument, type=Path)
    args = parser.parse_args()
    generate(args.data, args.source, args.output)
