"""Map the pointed lights of Castle Volkihar to the Tamriel tower shells."""
from functools import lru_cache

import numpy as np

from FindWindows import bearing, placed, rotation
from OutwardWindows import wall_position
from WindowExterior import street_access

# The guild hall and ruins have different local origins, heights and scales.
# Coordinates below are relative to the main entrance, in the axes of the
# towers. The three numbers identify one particular physical light. Other
# openings use the same wall, without creating windows on the street.
HALL = 0x02000803
RUINS = 0x0200285A
ENTRANCES = {HALL: (0x02002441, 0x02002888), RUINS: (0x0200AC28, 0x0200D15B)}
KEEP, EAST, WEST, NORTH, SOUTH = 0x020081B5, 0x0200DD5D, 0x0200DD5E, 0x0200DD5F, 0x0200DD60
GLASS = 0x02009B7F

# Placed interior reference, exterior tower, and coordinates of the outer
# light. Each matching pair uses a single physical aperture on each side.
PAIRS = {
    # Entry hall
    0x020139B7: (KEEP, -639, 218, 978),
    0x020139B8: (KEEP, 512, 218, 978),
    0x020139B6: (KEEP, 1370, -499, 921),
    0x02009B80: (KEEP, -1370, -273, 921),
    # Guild hall and curved gallery
    0x020138AD: (EAST, 2672, -2085, 3290),
    0x020138AC: (EAST, 2995, -2085, 2294),
    0x020138AE: (EAST, 3418, -2608, 2121),
    0x02019AA3: (EAST, 3264, -4252, 2531),
    # Rear gallery and stairs in the ruins
    0x0200AC30: (NORTH, -3418, -6643, 1203),
    0x02018F9E: (SOUTH, 3418, -8607, 2294),
    0x0200ADDE: (SOUTH, 3418, -8284, 3290),
    0x02018F99: (SOUTH, 3211, -6701, 3954),
    0x0200AE16: (SOUTH, 1387, -8922, 4664),
    0x0200AE13: (SOUTH, 1095, -8922, 3827),
}

# Seed positions for unpaired apertures. A ray bundle must find a matching
# vertical wall and clear space outside before accepting an outward view.
PROJECT = {
    # Round guild hall bay wraps the three straight faces of the east tower.
    0x02019AA4: (EAST, 2640, -4826, 2531),
    0x02019AA2: (EAST, 3378, -4128, 2531),
    0x02019AA1: (EAST, 3719, -3600, 2531),
    0x02019AA0: (EAST, 3719, -3420, 2531),
    0x02019A9D: (EAST, 3724, -3196, 2981),
    0x02019A9E: (EAST, 3624, -3096, 2981),
    0x02019A9F: (EAST, 2800, -2085, 2531),
    0x02019A94: (KEEP, 1671, -1114, 820),
    0x02013AEA: (WEST, -1417, -4826, 970),
    0x02013AE6: (0x0200DD64, 2192, -5820, 1110),
    0x0201388F: (EAST, 2666, -4826, 1510),
    0x0201388C: (EAST, 2546, -4826, 1510),
    0x02019809: (NORTH, -3418, -8180, 2287),
    0x02019808: (NORTH, -3418, -7985, 2287),
    0x0200AC2F: (NORTH, -3719, -7568, 2287),
    0x0200AC2E: (NORTH, -3418, -7053, 2283),
    0x02018827: (NORTH, -3418, -8430, 976),
    0x02018826: (NORTH, -3418, -8600, 1100),
    0x0200AE20: (NORTH, -3418, -7034, 920),
    0x02018F9D: (SOUTH, 3418, -8690, 2160),
    0x02018F9C: (SOUTH, 3418, -7950, 3338),
    0x02018F92: (SOUTH, 1525, -6180, 1700),
    0x0200ADE5: (SOUTH, 3418, -8720, 2028),
    0x0200ADE0: (0x0200DD61, -106, -7696, 1510),
    0x0200ADDF: (0x0200DD61, 86, -7696, 1696),
    0x0200ADE2: (0x0200DD61, -426, -7696, 1440),
    0x0200ADE1: (0x0200DD61, -618, -7696, 1251),
    0x0200AD30: (NORTH, -941, -8922, 1050),
    0x0200ACB8: (NORTH, -1139, -8922, 1050),
}


def rectangle(p):
    # The narrow waist spans 16.4 x 60.8 units before the painted border.
    # Keep both tapered ends of the lancet in the original NIF.
    s = p.ref.scale
    if (p.texture == 'whwindowmaps.dds' and abs(p.w/s-21.766) < .15
            and abs(p.h/s-92.425) < .15 and 'tilted' not in p.issues):
        return 15.*s, 59.*s


def matches(buildings):
    world = buildings.world
    refs = world.refs
    if KEEP not in refs or ENTRANCES[HALL][1] not in refs:
        return
    origin = refs[ENTRANCES[HALL][1]].xyz
    axes = rotation(*refs[KEEP].angles)

    @lru_cache(maxsize=10)
    def geometry(fid):
        r = refs[fid]
        name = world.meshes[r.base]
        triangles = buildings.local(name)[0] @ rotation(*r.angles).T*r.scale+r.xyz
        return list(placed(buildings.glass(name), r)), triangles

    for fid in sorted(PAIRS.keys() | PROJECT.keys()):
        r = refs.get(fid)
        if not r or r.base != GLASS or r.cell not in ENTRANCES:
            continue
        door, link = (refs[i] for i in ENTRANCES[r.cell])
        if door.cell != r.cell or door.link != link.fid or link.link != door.fid or link.world != 0x3C:
            continue
        single = list(placed(buildings.glass(world.meshes[r.base]), r))
        if len(single) != 1 or not rectangle(single[0]):
            continue
        pane = single[0]
        width, height = rectangle(pane)
        indoor = pane.center + pane.normal*1.10
        n = -pane.normal
        yaw, issues = bearing(door, link)
        if issues:
            continue
        direction = rotation(0, 0, yaw) @ n
        paired = fid in PAIRS
        shell, *offset = (PAIRS if paired else PROJECT)[fid]
        if shell not in refs or refs[shell].world != link.world:
            continue
        target = origin + axes @ offset
        lights, triangles = geometry(shell)
        if paired:
            choices = [p for p in lights if np.linalg.norm(p.center-target) < 2. and
                       p.normal @ direction > .69 and rectangle(p)]
            if len(choices) != 1:
                continue
            other = choices[0]
            outside, outward = other.center, other.normal
            w, h = rectangle(other)
        else:
            outside = wall_position(triangles, target, direction, 260.)
            if outside is None:
                continue
            outward = direction
            w, h = width, height
        if street_access(triangles, outside, outward, w, h, .90) == 'blocked':
            continue
        fields = 'cell door linked ref base exteriorRef'.split()
        row = {k: f'{v:08X}' for k, v in zip(fields, (r.cell, door.fid, link.fid, fid, r.base, shell))}
        coords = (*indoor, *n[:2], width, height, *outside, *outward[:2], h/height)
        row.update((k, f'{v:.7f}') for k, v in zip('x y z nx ny w h X Y Z NX NY scale'.split(), coords))
        row.update(status='candidate' if paired else 'outward', material='clear', editor=world.cells[r.cell])
        if paired:
            row.update(exteriorW=f'{w:.7f}', exteriorH=f'{h:.7f}')
        yield row
