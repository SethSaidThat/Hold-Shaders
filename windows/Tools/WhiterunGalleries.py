"""Fit the roof windows in Whiterun and the two upper galleries in Dragonsreach.

Use with the base-game survey before rebuilding the window, shelter and sun tables.
The palace gallery is much wider on the outside. All four lights along each
side need the same wall plane even where the last opening overlaps a roof.
"""
from collections import defaultdict

import numpy as np

from CityWindows import interior
from FindWindows import bearing, rotation
from OutwardWindows import wall_position
from WindowExterior import street_access
from WindowShelter import read_table

# Main threshold, exterior door, shell, and horizontal scale.
FACINGS = {
    0x165A3: (0x16707, 0x1A704, 0x56AC0, .70),
    0x165B3: (0x16607, 0x1A6F5, 0x1BF79, .70),
    0x165B6: (0x165C9, 0x1A6F3, 0x4CC29, .65),
}

GALLERY = {0xD06CE, 0x878C2, 0x878C4, 0x878C7}
ROOFS = {0x5D20D, 0x5D217, 0x5D254, 0x5D25E}


def additions(buildings, survey):
    world = buildings.world
    for cell, (entry, exit_id, owner, scale) in FACINGS.items():
        door, link, shell = (world.refs[k] for k in (entry, exit_id, owner))
        if door.cell != cell or door.link != link.fid or link.link != door.fid or shell.world != link.world:
            raise ValueError(f'Unexpected entrance for {cell:08X}')
        turn = rotation(0, 0, bearing(door, link)[0])
        vertices = buildings.local(world.meshes[shell.base])[0]
        verts = vertices @ rotation(*shell.angles).T * shell.scale + shell.xyz
        walls = defaultdict(list)
        for row in survey:
            if int(row['cell'], 16) != cell:
                continue
            fid = int(row['ref'], 16)
            if fid not in GALLERY | ROOFS | {0xDCAF4}:
                continue
            ref = world.refs[fid]
            if ref.cell != cell or ref.base != int(row['base'], 16):
                raise ValueError(f'Changed wall at {fid:08X}')
            inside, n = interior(row, ref)
            inside -= n * (.9 if fid in ROOFS else 1.15)
            direction = turn @ n
            predicted = link.xyz + turn @ (inside - door.xyz) * scale
            # Sample from the same starting depth at each light. An inner
            # gable behind the end of the row must not split the projection.
            hit = wall_position(verts, predicted, direction, 850 if fid in GALLERY else 240)
            walls[tuple(n.round(3))].append((row, inside, predicted, direction, hit))
        for wall in walls.values():
            depths = [float((hit - v) @ d) for _, _, v, d, hit in wall if hit is not None]
            if not depths:
                raise ValueError('Could not locate gallery wall')
            depth = max(depths)
            for row, inside, v, direction, hit in wall:
                outside = v + direction * depth
                w, h = (float(row[k]) for k in 'wh')
                if street_access(verts, outside, direction, w * scale, h * scale, .9) == 'blocked':
                    raise ValueError(f'Covered window {row["ref"]}')
                add = dict(row, door=f'{entry:08X}', linked=f'{exit_id:08X}', material='diamond',
                           status='outward', exteriorRef=f'{owner:08X}', residual=f'{abs(depth):.2f}',
                           flags='outward', scale=f'{scale:.7f}')
                for key, value in zip('x y z X Y Z NX NY'.split(), (*inside, *outside, *direction[:2]), strict=True):
                    add[key] = f'{value:.7f}'
                yield add


def extend(buildings, folder, additional):
    rows = list(additions(buildings, read_table(folder / 'Discovery.tsv')))
    if len(rows) != 14:
        raise ValueError('Unexpected Whiterun roof and gallery count')
    refs = {row['ref'] for row in rows}
    return [r for r in additional if r['ref'] not in refs] + rows
