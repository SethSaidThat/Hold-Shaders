# SPDX-License-Identifier: GPL-3.0-or-later
"""Match farmhouse sashes and add windows at the embassy and in Solitude.

Supply Skyrim Data, the previous generated tables, and a different output directory.
Run alongside WindowSun and WindowShelter with PyNifly on the Python path.
"""
import argparse
from collections import defaultdict
import csv
import tempfile
from pathlib import Path

import numpy as np
import WindowShelter as weather
import WindowSun as sun
from WindowExterior import street_access


def check(condition, message):
    if not condition:
        raise ValueError(message)


def point(row, columns="xyz"):
    return np.array([float(row[name]) for name in columns])


def assign(row, columns, values):
    row.update({field: f"{number:.7f}" for field, number in zip(columns, values, strict=True)})


def key(row):
    return tuple(row[field] for field in weather.KEY)


def farmhouses(buildings, rooms, street):
    """Pair each sash in wall order, even when two projections chose the same pane."""
    inside, outside = defaultdict(list), defaultdict(list)
    for r in rooms:
        if r['material'] == 'sash':
            inside[r['ref']].append(r)
    for r in street:
        if r['style'] == 'sash':
            outside[r['ref']].append(r)

    groups = defaultdict(list)
    for ref, room in sorted(inside.items()):
        faces = outside[ref]
        if len(faces) != 5 or len(room) != 6:
            continue
        room.sort(key=lambda r: float(r['y']))
        sample = faces[0]
        owner = sample['shell']
        shell = buildings.world.refs[int(owner, 16)]
        check(not shell.modded and shell.base == int(sample['base'], 16)
              and shell.base in {0x84A, 0x715FA, 0x1307A, 0x6F15A, 0x1307B, 0x6F14C},
              'Unexpected farmhouse exterior')
        check(all(f['shell'] == owner and f['reason'] == 'open' and
                  float(f['u0']) == 0. and float(f['u1']) == 1. for f in faces),
              'Expected full exterior panes')
        model = buildings.world.meshes[shell.base]
        side = {'00013C7E': -1, '0005AC22': 1}[room[0]['base']]
        glass = [p for p in buildings.glass(model) if p.normal[0]*side > .999 and not p.issues]
        glass.sort(key=lambda p: p.center[1])
        check(len(glass) == len(room), 'Different window count in ' + model)
        rotation = weather.rotation(*point(sample, ('shell_rx', 'shell_ry', 'shell_rz')))
        origin = point(sample, ('shell_x', 'shell_y', 'shell_z'))
        scale = float(sample['shell_scale'])
        check(np.linalg.norm(origin - shell.xyz) < .01 and scale == 1., 'Unexpected shell placement')
        mesh = buildings.local(model)[0] @ rotation.T * scale + origin
        centers = [origin + rotation @ p.center * scale for p in glass]
        by_room = {key(r): r for r in faces}
        check(set(by_room) == set(map(key, room[:-1])) and room[-1]['status'] == 'outward',
              'Unexpected unmatched pane')
        for j, (r, p, center) in enumerate(zip(room, glass, centers, strict=True)):
            check(abs(float(r['y']) - float(room[0]['y']) - p.center[1] + glass[0].center[1]) < .01 and
                  abs(float(r['w']) - p.w) < .01 and abs(float(r['h']) - p.h) < .01,
                  'Inside and outside widths or spacing differ')
            face = by_room.get(key(r))
            if face is None:
                face = dict(sample, **{k: r[k] for k in weather.KEY})
                street.append(face)
            else:
                # Only repair a proven one-pane offset. Refuse a different layout.
                check(np.linalg.norm(centers[j+1] - point(face, 'XYZ')) < .01, 'Different exterior offset')
            normal = rotation @ p.normal
            normal[2] = 0.
            normal /= np.linalg.norm(normal)
            check(street_access(mesh, center, normal, p.w, p.h, float(face['bias'])) == 'open',
                  'Obstructed exterior pane')
            r['status'] = 'candidate'
            for item in (r, face):
                assign(item, 'XYZ', center)
                assign(item, ('NX', 'NY'), normal[:2])
            assign(face, 'WH', [p.w * scale, p.h * scale])
            groups[owner].append(r)
    check(len(groups) == 21 and sum(map(len, groups.values())) == 210, 'Unexpected farmhouse total')
    return groups


def embassy(rooms, street):
    """Project the upper barracks pane over the pitched roof without cutting a street hole."""
    import numpy as np
    from FindWindows import rotation

    def require(condition):
        if not condition:
            raise ValueError('Unexpected Thalmor Embassy barracks geometry')

    def point(row, fields):
        return np.array([float(row[k]) for k in fields])

    room = '0006DAA0'
    ref = '000CA5F2'
    lights = {r['ref']: r for r in rooms if r['cell'] == room}
    faces = [r for r in street if r['cell'] == room]
    require(ref not in lights and len(faces) == 2)
    low, high = lights['000CA43C'], lights['000CA5A6']
    high_pos = point(high, ('ref_x', 'ref_y', 'ref_z'))
    require(high['base'] == '00063E40' and high['status'] == 'outward'
            and high['door'] == '00075A4B' and high['linked'] == '00074069'
            and np.allclose(high_pos, [288., -688., 288.]))
    # Skyrim.esm places the same SMDeWinSol05 with the same rotation,
    # directly above 000CA43C. Only the north/south bay changes.
    shift = float(low['ref_y']) - high_pos[1]
    require(abs(shift + 288.) < .01 and float(high['scale']) == 1.)
    for face in faces:
        require(face['shell'] == '0007F304' and face['base'] == '0007F303'
                and face['world'] == '0000003C' and float(face['shell_scale']) == 1.)
    origin = point(faces[0], ('shell_x', 'shell_y', 'shell_z'))
    axes = rotation(*point(faces[0], ('shell_rx', 'shell_ry', 'shell_rz')))
    normal = axes[:, 1]
    require(np.linalg.norm(normal[:2] - point(high, ('NX', 'NY'))) < .0001)
    local = axes.T @ (point(high, 'XYZ') - origin)
    local[0] += shift
    # SThalmorBarracks.nif, local axes. The sill lies above the eave
    # and below the ridge. Place the entire projection two units past
    # the leading edge of that roof section, preserving the upper floor Z.
    half_w, half_h = point(high, 'wh') / 2.
    require(-49.0889 < local[0] - half_w and local[0] + half_w < 206.9106
            and 379.5716 < local[2] - half_h and local[2] + half_h < 593.3588)
    local[1] = 410.3446 + 2.
    row = dict(high, ref=ref, ref_y=low['ref_y'], y=f"{float(high['y']) + shift:.7f}")
    row.update((k, f'{v:.7f}') for k, v in zip('XYZ', origin + axes @ local, strict=True))
    rooms.append(row)
    return [row]


def angeline(rooms, street):
    """Recover upper lights, the stair and the two lower bays in Solitude."""
    house = [r for r in rooms if r['cell'] == '00016A11']
    outside = [r for r in street if r['cell'] == '00016A11']
    check({r['ref'] for r in house} == {'000626A6', '00062748', '00062752'}
          and len(house) == 3 and len(outside) == 1, 'Unexpected apothecary map')
    anchor = next(r for r in house if r['ref'] == '000626A6')
    glass = outside[0]
    check(glass['shell'] == '000A6E59' and glass['base'] == '00037F09'
          and anchor['door'] == '00016A68' and anchor['linked'] == '00037F24',
          'Unexpected apothecary shell')

    # SHmd_Apothecary is smaller than its interior. Measure the actual
    # facade in a frame at its door, rather than scaling the whole floor.
    c, s = np.cos(np.deg2rad(105.)), np.sin(np.deg2rad(105.))
    axes = np.array([[c, -s, 0.], [s, c, 0.], [0., 0., 1.]])
    origin = np.array([-63406.19140625, 106465.75, -8284.])
    check(np.linalg.norm(origin + axes @ [98.1546, 390.4755, 21.8462] -
                         point(anchor, 'XYZ')) < .02, 'Moved apothecary entrance')
    # At the root of each kit piece, local +Y is outdoors. Keep the sill
    # and setback used by the matching walls in the Winking Skeever.
    profiles = {
        '000609CC': (143., 129.5, 37., 61.),
        '00057033': (158., 135.68, 35.52, 65.96),
        '0006079A': (-303., 273.5, 37., 61.),
    }
    # Upper bays have 62.4 clear units between jambs. Stay below the
    # painted crown. The smaller side light uses the existing manor arch.
    arch = (58., 82., -5.5)
    manor = (28.416, 52.94425, -4.6716)
    # The two opposite upper bays span 165.956 units on both street
    # walls. Only the rear pair also shares that spacing in the room
    # at the supported projection scale. Keep the front views separate.
    span = 165.9562 / 288.
    entries = [
        # reference, base, placement, quarter turns, outside point, scale, exterior fit
        ('000626E5', '000609CC', (0., -1264., 288.), 2, (0., -330., 352.), span, None),
        ('000626E8', '000609CC', (288., -976., 288.), 0, (257.0469, 442.4777, 352.1832), 1.56, arch),
        ('000626F0', '000609CC', (576., -1840., 288.), 2, (257.0471, -309.5295, 352.1831), span, arch),
        ('000626F4', '000609CC', (288., -1840., 288.), 2, (91.0909, -309.5295, 352.1831), span, arch),
        ('000626F7', '000609CC', (287.999878, -1832., 288.), 3, (-151.9235, -62.3924, 329.274), .8, manor),
        ('000626FF', '000609CC', (576., -1840., 288.), 1, (480., -201., 352.), span, None),
        ('00062738', '000609CC', (-288., -976., 288.), 0, (91.0907, 442.4777, 352.1832), 1.56, None),
        ('00062750', '000609CC', (576., -976., 288.), 1, (480., 296.8686, 352.), span, None),
        ('000626D9', '00057033', (576., -1264., 0.), 1, (464., 131., 22.), .8, None),
        ('000626DC', '00057033', (576., -1260., 0.), 2, (97.8832, -257.5245, 21.8465), .8, None),
        ('0006270D', '0006079A', (576., -560., 0.), 2, (335., 652., 160.), .8, None),
    ]
    added = []
    for ref, base, pivot, turns, far, scale, fit in entries:
        depth, rise, width, height = profiles[base]
        axis = np.array([(0., 1., 0.), (1., 0., 0.), (0., -1., 0.), (-1., 0., 0.)][turns])
        normal = axis if depth > 0. else -axis
        inside = pivot + axis * depth - normal * 1.15 + [0., 0., rise]
        target = origin + axes @ far
        outward = axes @ normal
        row = dict(anchor, ref=ref, base=base, status='candidate' if fit else 'outward')
        assign(row, ['ref_x', 'ref_y', 'ref_z', 'ref_rz'], [*pivot, turns*np.pi/2])
        assign(row, 'x y z nx ny w h X Y Z NX NY scale'.split(),
               [*inside, *normal[:2], width, height, *target, *outward[:2], scale])
        added.append(row)
        if fit:
            w, h, correction = fit
            panel = dict(glass, **{k: row[k] for k in weather.KEY})
            assign(panel, 'X Y Z NX NY W H'.split(),
                   [*target[:2], target[2]+correction, *outward[:2], w, h])
            street.append(panel)
    rooms.extend(added)
    return added


def generate(data, source, output):
    check(source.resolve() != output.resolve(), 'Use a separate output directory')
    tables = {}
    for name in ('Windows', 'Exterior', 'Sun', 'Shelter'):
        with (source / (name+'.tsv')).open(encoding='utf-8-sig', newline='') as f:
            tables[name] = list(csv.DictReader(f, delimiter='\t'))
    rooms, street = tables['Windows'], tables['Exterior']
    with tempfile.TemporaryDirectory() as scratch:
        buildings = weather.Buildings(data, Path(scratch))
        buildings.archive.roots = []
        original_splits = len(street) - len(set(map(key, street)))
        groups = farmhouses(buildings, rooms, street)
        groups['0007F304'] = embassy(rooms, street)
        groups['000A6E59'] = angeline(rooms, street)
        faces = {key(r): r for r in street}
        check(len(street) - len(faces) == original_splits, 'Changed split-pane count')
        for shell, rows in groups.items():
            print(shell, rows[0]['editor'], len(rows), flush=True)
            for row in rows:
                ref = buildings.world.refs[int(row['ref'], 16)]
                check(not ref.modded and ref.cell == int(row['cell'], 16) and ref.base == int(row['base'], 16)
                      and np.linalg.norm(ref.xyz-point(row, ['ref_x','ref_y','ref_z'])) < .02, 'Unexpected roof or wall')
            roof = buildings.nearby(rows)
            lo, hi = roof.min(axis=1), roof.max(axis=1)
            scene, meshes, origin = sun.geometry(buildings, rows)
            check(meshes and not buildings.missing, 'Missing building meshes')
            for row in rows:
                panel = faces.get(key(row))
                center = point(panel or row, 'XYZ')
                normal = np.r_[point(row, ['NX', 'NY']), 0.]
                size = point(panel, 'WH') if panel else point(row, 'wh') * float(row['scale'])
                opening = (center, normal, *size, shell)
                with np.errstate(invalid='ignore', divide='ignore'):
                    cover = weather.measure(roof, lo, hi, opening)
                mask = sun.visibility(scene, origin, opening, row['material'])
                check(len(mask) == len(sun.SKY), 'Invalid sunlight grid')
                for name, fields in [('Shelter', dict(zip(weather.HEADER[5:],cover,strict=True))),
                                     ('Sun', {'visibility':mask})]:
                    existing = next((r for r in tables[name] if key(r) == key(row)), None)
                    if existing is None:
                        tables[name].append({**dict(zip(weather.KEY,key(row))), **fields})
                    else:
                        existing.update(fields)
    output.mkdir(parents=True, exist_ok=True)
    for name, entries in tables.items():
        if name != 'Exterior':
            check(len(entries)==len(rooms) and set(map(key,entries))==set(map(key,rooms)), 'Unpaired weather data')
        with (output / (name+'.tsv')).open('w', newline='', encoding='utf8') as f:
            writer = csv.DictWriter(f, fieldnames=entries[0].keys(), delimiter='\t', lineterminator='\n')
            writer.writeheader()
            writer.writerows(entries)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ('data', 'source', 'output'):
        parser.add_argument(argument, type=Path)
    args = parser.parse_args()
    generate(args.data, args.source, args.output)


