"""Pair farmhouse sashes and Riften glass by the layout of each window bay."""

from collections import defaultdict
import math

import numpy as np
from BuildWindows import material
from FindWindows import placed


TEXTURES = {'farmwindowinterior01.dds', 'riftenwindows02.dds'}
VALID_FLAGS = {'ok', 'multiple_exits', 'duplicate', 'distant'}

# Heartwood Mill has both interior bays on the rear wall, yet the farmhouse
# shell has both on the entrance wall. Keep it out of the two-way matcher.
EXTRA_SHELLS = {
    0x000161FE: 0x000B8CC5,  # Heartwood Mill, rtfarmhouse01.nif
}


def point(row):
    return np.array([float(row[k]) for k in 'XYZ'])


def prepare(row, pane, style, anchor):
    out = dict(row, material=style, status='candidate')
    for k in ('door', 'linked', 'exteriorRef', 'scale'):
        out[k] = anchor[k]
    for k, value in zip(('X', 'Y', 'Z', 'NX', 'NY'), (*pane.center, *pane.normal[:2])):
        out[k] = f'{value:.5f}'
    for axis in 'xy':
        out[axis] = f"{float(row[axis])-float(row['n'+axis])*1.15:.5f}"
    if style == 'clear':
        for axis in 'wh':
            out[axis] = f"{float(row[axis])-5:.5f}"
    return out


def fit(rows, anchor, panes, style):
    """Lock one survey hit, then find its neighbors at their actual spacing.

    The survey scale estimates the building footprint. In particular a scaled
    Riften interior still has full-size panes on 34.67 by 42 unit centers.
    """
    normal = np.array([float(anchor['NX']), float(anchor['NY']), 0.])
    panes = [p for p in panes if p.texture == anchor['texture'] and
             not p.issues and p.normal @ normal > .999 and
             abs(p.h - (38 if style == 'clear' else 46)) < .2]
    if not panes:
        return None
    centers = np.array([p.center for p in panes])
    index = np.linalg.norm(centers-point(anchor), axis=1).argmin()
    origin = centers[index]
    if np.linalg.norm(origin-point(anchor)) > 2.5:
        return None
    tangent = np.array([-normal[1], normal[0], 0.])
    inner = np.array([-float(anchor['ny']), float(anchor['nx'])])
    offsets = np.array([[float(r[k])-float(anchor[k]) for k in 'xyz'] for r in rows])
    expected = origin + np.outer(offsets[:, :2] @ inner, tangent)
    # The ends of the longhouses have a projecting central bay. The two
    # shoulders use the very same reference and face in the same direction.
    expected += np.outer(offsets[:, :2] @ [inner[1], -inner[0]], normal)
    expected[:, 2] += offsets[:, 2]
    errors = np.linalg.norm(expected[:, None, :]-centers, axis=2)
    result = []
    cost = 0.
    for i, j in enumerate(errors.argmin(axis=1)):
        if errors[i, j] > (4 if style == 'clear' else 12):
            continue
        cost += errors[i, j] + min(80., np.linalg.norm(centers[j]-point(rows[i])))
        result.append((rows[i], panes[j]))
    minimum = 4 if style == 'clear' else max(3, math.ceil(.7*len(rows)))
    if len(result) < minimum or len({id(p) for _, p in result}) != len(result):
        return None
    return (-len(result), cost, float(anchor['residual'])), result


def matches(discovery, buildings):
    """Yield only additional pairs. Existing verified and surveyed glass wins."""
    occupied = defaultdict(list)
    bays = defaultdict(list)
    for row in discovery:
        if row['texture'] not in TEXTURES or set(row['flags'].split(',')) - VALID_FLAGS:
            continue
        if not all(0 < int(row[k], 16) < 0x1000000
                   for k in ('cell', 'door', 'linked', 'ref', 'base', 'exteriorRef')):
            continue
        if not .64 <= float(row['scale']) <= 1.26 or float(row['residual']) < 0:
            continue
        if material(row):
            occupied[row['exteriorRef']].append(point(row))
            continue
        # Reuse the same measured face dimensions as the single-door pass.
        style = material(dict(row, status='candidate', flags='ok', residual='0', scale='1'))
        if not style:
            continue
        normal = tuple(round(float(row[k]), 2) for k in ('nx', 'ny'))
        level = round(float(row['z'])/100) if style == 'sash' else 0
        bays[row['cell'], row['ref'], normal, level, style].append(row)

    world = buildings.world
    best = []
    for (*_, style), rows in bays.items():
        choices = []
        shells = {}
        for anchor in rows:
            fid = anchor['exteriorRef']
            shell = world.refs[int(fid, 16)]
            linked = world.refs[int(anchor['linked'], 16)]
            if not shell.world or shell.world != linked.world:
                continue
            if float(anchor['residual']) > (165 if style == 'clear' else 400):
                continue
            if fid not in shells:
                shells[fid] = list(placed(buildings.glass(world.meshes[shell.base]), shell))
            match = fit(rows, anchor, shells[fid], style)
            if match:
                score, pairs = match
                choices.append((score, anchor, pairs, style))
        if choices:
            best.append(min(choices, key=lambda item: item[0]))
    for _, anchor, pairs, style in sorted(best, key=lambda item: item[0]):
        used = occupied[anchor['exteriorRef']]
        if any(math.dist(p.center, pos) < 2.5 for _, p in pairs for pos in used):
            continue
        for row, pane in pairs:
            used.append(pane.center)
            yield prepare(row, pane, style, anchor)
