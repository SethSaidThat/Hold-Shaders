"""Match the upper entrance windows of the Blue Palace to its courtyard."""
import argparse
import csv
from pathlib import Path
import sys
import tempfile

import numpy as np

import BuildWindows
import CapitalWindows
from FindWindows import bearing, placed, rotation
import WindowExterior
import WindowShelter as shelter


CELL = '00016A04'
SHELL = 0x801E3
ENTRY = 0x90E68
# In room X order, the doorway is under the middle window. The courtyard
# model has glass only at the two ends. Its leading and trim have separate
# surfaces at the same height, so identify the glass by both spans.
FOYER = ('0006CE0C', '0006CD36', '0006CD35')


def matches(buildings, discovery):
    world = buildings.world
    shell = world.refs[SHELL]
    door, link = world.refs[0x16B2A], world.refs[0x37F60]
    if (shell.base != 0x2E4D0 or shell.modded or not shell.world or link.world != shell.world
            or door.cell != int(CELL, 16) or door.link != link.fid or link.link != door.fid):
        raise ValueError('Unexpected Blue Palace entrance')
    yaw, issues = bearing(door, link)
    if issues:
        raise ValueError(issues)
    turn = rotation(0., 0., yaw)
    face = rotation(*shell.angles)
    mesh = world.meshes[shell.base]
    pieces = buildings.glass(mesh)
    outside = []
    for y in (456., -456.):
        center = np.array([920., y, -173.])
        found = [p for p in pieces if np.linalg.norm(p.center-center) < .5
                 and p.normal[0] < -.999 and abs(p.w-66.) < .1 and abs(p.h-148.) < .1]
        if len(found) != 1:
            raise ValueError(f'Courtyard glass changed near {center}')
        outside.append(next(placed(found, shell)))

    # The vestibule projects out into the court. Its front is 304 units
    # beyond the two side lights. Starting the central view at the rear
    # wall leaves the backs of the upper arches suspended across the sky.
    portico = world.refs[ENTRY]
    if portico.modded or portico.world != shell.world or portico.base != 0x90E67:
        raise ValueError('Unexpected Blue Palace vestibule')
    panels = buildings.glass(world.meshes[portico.base])
    front = [p for p in panels if abs(p.center[0]+152.) < .5 and abs(abs(p.center[1])-152.) < .5
             and abs(p.center[2]-83.) < .5 and abs(p.w-66.) < .5 and abs(p.h-148.) < .5
             and p.normal[0] < -.999]
    if len(front) != 2 or front[0].center[1] * front[1].center[1] >= 0:
        raise ValueError('Missing glass on the Blue Palace vestibule')
    entrance = list(placed(front, portico))
    rows = [r for r in discovery if r['cell'] == CELL and r['ref'] in FOYER]
    if len(rows) != 3 or {r['ref'] for r in rows} != set(FOYER):
        raise ValueError('Expected three entrance lights')
    rows.sort(key=lambda r: FOYER.index(r['ref']))
    middle = (outside[0].center + outside[1].center) / 2.
    normal = face @ [-1., 0., 0.]
    target = (entrance[0].center + entrance[1].center) / 2.
    if (np.linalg.norm(target-middle-normal*304.) > .25
            or any(p.normal @ normal < .999 for p in entrance)):
        raise ValueError('Blue Palace vestibule no longer lines up with the foyer')
    middle = target
    span = np.linalg.norm(outside[0].center - outside[1].center)
    pitch = float(rows[-1]['x']) - float(rows[0]['x'])
    if abs(pitch - 576.) > .1 or not .5 < span/pitch < 1.6:
        raise ValueError('The measured spacing no longer fits the wall camera')
    for index, row in enumerate(rows):
        ref = world.refs[int(row['ref'], 16)]
        inner = CapitalWindows.opening(row['texture'], float(row['w']), float(row['h']), False)
        point = np.array([float(row[k]) for k in 'xyz'])
        if (ref.modded or ref.base != 0x6D728 or ref.cell != door.cell
                or row['base'] != '0006D728' or row['door'] != '00016B2A' or row['linked'] != '00037F60'
                or not inner or inner[0] != 'palace' or float(row['ny']) > -.999
                or np.linalg.norm(point-[-1440+288*index, -1000, 717]) > .2):
            raise ValueError(f"Unexpected palace window {row['ref']}")
        predicted = link.xyz + turn @ (point-door.xyz)
        if index != 1:
            pane = outside[index//2]
            outer = CapitalWindows.opening(pane.texture, pane.w, pane.h, 'irregular' in pane.issues)
            if not outer or outer[0] != 'palace' or pane.normal @ normal < .999:
                raise ValueError('Unexpected courtyard light')
            yield CapitalWindows.fitted(dict(row, flags='ok'), inner, SHELL, pane, outer,
                                       np.linalg.norm(pane.center-predicted))
            continue

        # Only the projection moves. The room still has three openings
        # and only the two outer lights have one-to-one street partners.
        point[:2] -= 1.15 * np.array([float(row[k]) for k in ('nx', 'ny')])
        result = dict(row, status='outward', material='clear', exteriorRef=f'{ENTRY:08X}',
                      flags='outward', scale=f'{span/pitch:.7f}', residual=f'{np.linalg.norm(middle-predicted):.2f}',
                      exteriorW='', exteriorH='', exteriorDZ='', exteriorBias='')
        values = (*point, *inner[1:3], *middle, *normal[:2])
        fields = 'x y z w h X Y Z NX NY'.split()
        result.update((k, f'{v:.7f}') for k, v in zip(fields, values, strict=True))
        yield result


def update(folder, buildings):
    """Rebake only this wall, leaving other buildings and existing patches alone."""
    import WindowSun

    extra = list(matches(buildings, shelter.read_table(folder/'Discovery.tsv')))
    windows = [dict(zip(BuildWindows.HEADER, row, strict=True))
               for row in BuildWindows.build(folder, extra) if row[0] == CELL and row[3] in FOYER]
    if len(windows) != 3:
        raise ValueError('Incomplete Blue Palace survey')
    anchors = {WindowExterior.key(r): r for r in extra}
    street = [dict(zip(WindowExterior.HEADER, row, strict=True))
              for row in WindowExterior.measure(buildings, windows, anchors)]
    if len(street) != 2 or any(r['status'] != 'candidate' for r in street):
        raise ValueError('The courtyard glass is obstructed')

    def key(r):
        return tuple(r[k] for k in shelter.KEY)

    buildings.fits.update((key(r), r) for r in extra)
    roof = buildings.nearby(windows)
    lo, hi = roof.min(axis=1), roof.max(axis=1)
    scene, meshes, origin = WindowSun.geometry(buildings, windows)
    weather, sunlight = [], []
    for row in windows:
        aperture = buildings.aperture(row)
        cover = shelter.measure(roof, lo, hi, aperture)
        sky = WindowSun.visibility(scene, origin, aperture, row['material'])
        weather.append(dict(zip(shelter.HEADER, [*key(row), *cover], strict=True)))
        sunlight.append(dict(zip(shelter.KEY, key(row), strict=True), visibility=sky))
    if buildings.missing:
        raise ValueError(f'Missing geometry: {buildings.missing}')

    for name, additions in (('Additional', extra), ('Windows', windows), ('Exterior', street),
                            ('Shelter', weather), ('Sun', sunlight)):
        path = folder / (name + '.tsv')
        rows = shelter.read_table(path)
        remaining = [r for r in rows if r['cell'] != CELL or r['ref'] not in FOYER]
        for row in sorted(additions, key=key):
            index = next(i for i, other in enumerate(remaining)
                         if other['cell'] == CELL and key(other) > key(row))
            remaining.insert(index, row)
        with path.open('w', encoding='ascii', newline='') as stream:
            writer = csv.DictWriter(stream, fieldnames=list(rows[0]), delimiter='\t', lineterminator='\n')
            writer.writeheader()
            writer.writerows(remaining)
        print(name, len(remaining))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data', type=Path, required=True)
    parser.add_argument('--pynifly', type=Path)
    parser.add_argument('--folder', type=Path, default=shelter.GENERATED)
    args = parser.parse_args()
    if args.pynifly:
        sys.path.insert(0, str(args.pynifly.resolve()))
    with tempfile.TemporaryDirectory(dir=args.folder) as tmp:
        update(args.folder, shelter.Buildings(args.data, Path(tmp)))

