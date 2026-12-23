"""High Hrothgar's gallery uses two adjoining kit pieces for each lancet."""
import numpy as np

from FindWindows import placed, rotation
from OutwardWindows import wall_position
from WindowExterior import street_access
from WindowShelter import UPPER_CLEARANCE

CELL = '00087764'
SHELL = 0x8118D
# The two entrance pieces have an inverted NIF root. Skyrim replaces the
# root with the reference transform, so remove the extra half turn in place.
FLIPPED = {0xA28FE, 0xA85E9}

# Room centre (rounded), linked room door, measured exterior centre or
# a point on the wall for a room-only view, facing, two-way glass.
# The straight gallery and the wing across the courtyard have separate
# doors. Keeping those anchors separate avoids fitting one stretched view.
EAST = (1., 0.)
WEST = (-1., 0.)
TURN = (0.64278761, -0.76604444)
BACK = (-TURN[0], -TURN[1])
GALLERY = (
    # Courtyard. The 32-wide strips at X=53856 are the stone jambs.
    ((-1376, 152), 0x87783, (53792, -35200), EAST, True),
    ((-1888, 152), 0x87783, (53792, -34688), EAST, True),
    ((-2400, 152), 0x87783, (53824, -34464), EAST, False),
    ((1056, 152), 0x877A0, (53824, -36736), EAST, False),
    ((1568, 152), 0x877A0, (53792, -36992), EAST, True),
    ((2080, 152), 0x877A0, (53824, -37760), EAST, False),
    ((2592, 152), 0x877A0, (53794, -38080), EAST, False),
    ((-2665, 223), 0x87783, (53708.8344, -34226.392), TURN, False),
    ((-3108, 479), 0x87783, (53953.9672, -34020.696), TURN, False),
    ((-3552, 735), 0x87783, (54199.08, -33815.01), TURN, True),
    # The back gallery has two open lower windows and three covered by
    # HHLgBayWinCover01. Only the transoms above the covers are exposed.
    ((-1888, -888), 0x877A0, (52832, -35136), WEST, True),
    ((-2400, -888), 0x87783, (52768, -34176), WEST, True),
)
TRANSOMS = (
    ((-3628, -422), 0x87783, (53540.8, -33030.5), BACK, True),
    ((-4072, -166), 0x87783, (53933., -32701.4), BACK, True),
)

# Full-height lights in the roof gallery face square recesses. Keep their
# widths and both cameras at unit scale. The two sides of the bent corner
# are one light, so use adjoining wall points instead of distant recesses.
CLERESTORY = (
    ((1312, -259), 0x877A0, (53408, -36992), EAST, True),
    ((-2144, -259), 0x87783, (53408, -34688), EAST, True),
    ((-2638, -259), 0x87783, (53408, -33991), EAST, False),
    ((-2664, -252), 0x87783, (53420, -33967), TURN, False),
    ((-3535, 251), 0x87783, (53952.19, -33520.90), TURN, True),
    ((-3979, 507), 0x87783, (54349.47, -33197.99), TURN, True),
)


def upper_window(rows, xy, world):
    found = [r for r in rows if r['texture'] == 'hhwin02.dds'
             and np.linalg.norm(np.array([float(r[k]) for k in 'xyz']) - [*xy, -320]) < .8
             and abs(float(r['h']) - 128) < .1]
    if len(found) != 1:
        raise ValueError(f'Missing clerestory at {xy}')
    row = found[0]
    ref = world.refs[int(row['ref'], 16)]
    if ref.cell != int(CELL, 16) or ref.base != int(row['base'], 16) or ref.modded:
        raise ValueError(f"Unexpected clerestory reference {row['ref']}")
    n = np.array([float(row['nx']), float(row['ny']), 0.])
    n /= np.linalg.norm(n)
    point = np.array([float(row[k]) for k in 'xyz'])
    center = point - 1.15 * n
    width = float(row['w']) - 4.
    if row['ref'] == '0009AA11':
        # Keep the jamb inset at the outer edges only. The two directions
        # meet inside a single pane without a wooden divider. The 1.15
        # bias requires a little more width on the angled join.
        sign = 1. if n[0] < .25 else -1.
        center += sign * 1.22 * np.array([-n[1], n[0], 0.])
        width += 2.44
    return row, center, n, width


def halves(rows, world, height):
    for row in rows:
        if (row['cell'] != CELL or row['texture'] != 'hhwin02.dds' or
                abs(float(row['w']) - 32) > .1 or abs(float(row['h']) - height) > .1):
            continue
        ref = world.refs[int(row['ref'], 16)]
        if ref.cell != int(CELL, 16) or ref.base != int(row['base'], 16) or ref.modded:
            raise ValueError(f"Unexpected gallery reference {row['ref']}")
        point = np.array([float(row[k]) for k in 'xyz'])
        normal = np.array([float(row['nx']), float(row['ny']), 0.])
        if ref.base in FLIPPED:
            point[1:] = 2 * ref.xyz[1:] - point[1:]
            normal[1] *= -1
        yield row, point, normal / np.linalg.norm(normal)


def join(parts, xy, z):
    target = np.array([*xy, z])
    pair = [(r, p, n) for r, p, n in parts if np.linalg.norm(p - target) < 17]
    if len(pair) != 2:
        raise ValueError(f'Expected two halves at {target}, found {len(pair)}')
    (row, a, n), (other, b, m) = sorted(pair, key=lambda part: part[0]['ref'])
    center = (a + b) / 2
    if (row['ref'] == other['ref'] or n @ m < .9999 or abs((a - b) @ n) > .3 or
            abs(np.linalg.norm(a - b) - 32) > .5 or np.linalg.norm(center - target) > .8):
        raise ValueError(f'Gallery halves no longer meet at {target}')
    return row, center - 1.15 * n, n


def corner_views(rows, world, triangles, altitude):
    """Keep one camera across the bent upper light, even when the eye moves."""
    halves = []
    for xy, _, site, facing, paired in CLERESTORY:
        if paired:
            continue
        row, inside, normal, width = upper_window(rows, xy, world)
        face = np.array([*facing, 0.])
        wall = wall_position(triangles, np.array([*site, altitude]), face, 160.)
        if row['ref'] != '0009AA11' or wall is None:
            raise ValueError(f'Unexpected upper corner at {xy}')
        halves.append((xy, inside, normal, width, wall, face))
    if len(halves) != 2:
        raise ValueError('The upper corner needs both halves')

    def unit(v):
        return v / np.linalg.norm(v)

    # The room bends by 30 degrees and the outer wall by 50. Rotate the
    # complete opening about its midpoint, aligning the two bisectors.
    a = unit(sum(h[2] for h in halves))
    b = unit(sum(h[5] for h in halves))
    c, s = a @ b, a[0] * b[1] - a[1] * b[0]
    turn = np.array([[c, -s, 0.], [s, c, 0.], [0., 0., 1.]])
    pivot = sum(h[1] for h in halves) / 2
    # Clear the stone even at the outside edges of the angled panes.
    target = sum(h[4] for h in halves) / 2 + 7. * b
    for xy, inside, normal, width, wall, face in halves:
        outer = target + turn @ (inside - pivot)
        direction = turn @ normal
        tangent = np.array([-direction[1], direction[0], 0.])
        if (outer - wall) @ face - .5 * width * abs(tangent @ face) < 2.:
            raise ValueError(f'Upper corner intersects stone at {xy}')
        yield xy, (outer, direction)


def matches(buildings, discovery):
    rows = [r for r in discovery if r['cell'] == CELL]
    if not rows:
        return
    world = buildings.world
    shell = world.refs[SHELL]
    if shell.modded or shell.base != 0x8118C or shell.world != 0x3C:
        raise ValueError('Unexpected High Hrothgar exterior')
    name = world.meshes[shell.base]
    pieces = list(placed(buildings.glass(name), shell))
    local, _ = buildings.local(name)
    triangles = local @ rotation(*shell.angles).T * shell.scale + shell.xyz
    for layout, height, z, altitude in (
            (GALLERY, 128, -640, 23773.4335),
            (TRANSOMS, 64, -480, 23933.4335),
            (CLERESTORY, 128, -320, 23965.4335)):
        parts = list(halves(rows, world, height))
        corner = dict(corner_views(rows, world, triangles, altitude)) if layout is CLERESTORY else {}
        for xy, door_id, site, facing, paired in layout:
            if layout is CLERESTORY:
                source, inside, normal, width = upper_window(rows, xy, world)
            else:
                source, inside, normal = join(parts, xy, z)
                width = 60.
            door = world.refs[door_id]
            link = world.refs[door.link]
            if door.cell != int(CELL, 16) or link.link != door_id or link.world != shell.world:
                raise ValueError(f'Invalid gallery door {door_id:08X}')
            outward = np.array([*facing, 0.])
            target = np.array([*site, altitude])
            outer_height = 64 if layout is CLERESTORY and paired else height
            clear = outer_height - 6.
            if paired:
                # Check the recessed glass itself, including direction and size.
                found = [p for p in pieces if p.texture == 'hhwin01.dds' and not p.issues
                         and np.linalg.norm(p.center - target) < .5 and p.normal @ outward > .9999
                         and abs(p.w - 64) < .1 and abs(p.h - outer_height) < .1]
                if len(found) != 1:
                    raise ValueError(f'Missing exterior glass at {target}')
                outside = found[0].center
            elif xy in corner:
                outside, outward = corner[xy]
            else:
                outside = wall_position(triangles, target, outward, 160.)
            if outside is None or street_access(triangles, outside, outward, width, clear, .9) == 'blocked':
                raise ValueError(f'Obstructed gallery view at {target}')
            row = dict(source, door=f'{door_id:08X}', linked=f'{door.link:08X}', material='clear',
                       status='candidate' if paired else 'outward', exteriorRef=f'{SHELL:08X}',
                       flags='gallery' if paired else 'outward', scale='1.0000000',
                       residual=f'{np.linalg.norm(outside - target):.2f}')
            keys = 'x y z nx ny w h X Y Z NX NY exteriorW exteriorH exteriorDZ'.split()
            if paired and layout is CLERESTORY:
                outside = outside + UPPER_CLEARANCE[source['ref']] * outward
            values = (*inside, *normal[:2], width, height - 6., *outside, *outward[:2], width, clear, 0.)
            row.update((k, f'{v:.7f}') for k, v in zip(keys, values, strict=True))
            yield row

