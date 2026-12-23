# SPDX-License-Identifier: GPL-3.0-or-later
"""Restore the two banks of roof lights in Windhelm and the north wall in Ivarstead.

Supply Skyrim Data, the previous generated tables, and a different output directory.
Run alongside WindowSun and WindowShelter with PyNifly on the Python path.
"""
import argparse
import csv
import tempfile
from pathlib import Path

import numpy as np
import WindowShelter as weather
import WindowSun as sun


def check(condition, message):
    if not condition:
        raise ValueError(message)


def point(row, columns="xyz"):
    return np.array([float(row[name]) for name in columns])


def assign(row, columns, values):
    row.update({field: f"{number:.7f}" for field, number in zip(columns, values, strict=True)})


def key(row):
    return tuple(row[field] for field in weather.KEY)


def farmhouse(rooms, street):
    bank = sorted((r for r in rooms if r['ref'] == '0009E176'), key=lambda r: float(r['y']))
    matches = {key(r): r for r in street if r['shell'] == '00060784' and r['ref'] == '0009E176'}
    check(len(bank) == 6 and len(matches) == 5, 'Expected five previous links on Farmhouse04')
    previous = matches[key(bank[0])]
    origin = point(previous, ('shell_x', 'shell_y', 'shell_z'))
    angle = float(previous['shell_rz'])
    normal = np.array([-np.cos(angle), np.sin(angle)])
    tangent = np.array([np.sin(angle), np.cos(angle)])
    # Farmhouse04:14 has two groups of three panes. Match them by order,
    # keeping the narrow lights on either side of the central post.
    for row, offset, width in zip(bank, [-160, -96, -37, 37, 96, 160], [54, 54, 44, 44, 54, 54], strict=True):
        check(row['cell'] == '000139E7' and abs(float(row['w'])-width) < .01 and
              abs(float(row['y'])-576-offset) < .01, 'Unexpected farmhouse geometry')
        center = origin + np.r_[637 * normal + (offset + .00089) * tangent, 254.]
        if key(row) not in matches:
            panel = dict(previous, **{name: row[name] for name in weather.KEY})
            street.append(panel)
        else:
            panel = matches[key(row)]
        row['status'] = 'candidate'
        for record in (row, panel):
            assign(record, 'XYZ', center)
            assign(record, ('NX', 'NY'), normal)
        assign(panel, 'WH', [width, 46.])
    return bank


def windhelm(rooms, street):
    # Recover the glass size and inset from the same two stock roof modules.
    west = [r for r in rooms if r['ref'] in ('0007BAA7', '0007BAA9')]
    check(len(west) == 3 and all(r['base'] == '00079036' for r in west), 'Unexpected west roof')
    left = [r for r in rooms if r['ref'] == '000815FD' and r['base'] == '0007904D']
    right = [r for r in rooms if r['ref'] == '00081402' and r['base'] == '00079036']
    check(len(left) == len(right) == 3, 'Missing stock roof reference')
    openings = sorted((r for r in street if r['ref'] == '0007BAA9'), key=lambda r: float(r['Y']))
    check(len(openings) == 2 and all(r['shell'] == '0004B715' for r in openings), 'Unexpected street shell')
    # Same least-squares fit as Wall::fit. Outward-only glass cannot
    # contribute to the fitted wall, so project it through that fit.
    near = np.array([point(row) for row in west])
    far = np.array([point(row, 'XYZ') for row in west])
    u = near[:, 1] - near[:, 1].mean()
    west_scale = (u @ (far[:, 1] - far[:, 1].mean())) / (u @ u)
    move = far.mean(axis=0) - near.mean(axis=0)*west_scale
    check(.5 < west_scale < 1.6, 'Invalid west wall fit')
    added = []
    for index, (reference, y) in enumerate([('0007BAA7', -2048), ('0007BAA9', -1792)]):
        sibling = next(r for r in west if r['ref'] == reference)
        for template in right:
            x, dy, z = point(template)
            position = np.array([1280 + dy + 1728, y - (x - 2048), z - 192])
            if any(np.linalg.norm(point(row) - position) < .1 for row in west):
                continue
            row = dict(sibling, status='outward', w=template['w'], h=template['h'])
            assign(row, 'xyz', position)
            assign(row, 'XYZ', move + position*west_scale)
            assign(row, ['scale'], [west_scale])
            added.append(row)

        # WHStoneQuarterHouses01 has only one exterior opening per east
        # triplet. Use its centre pane for the return view.
        ref = ('0007BAA8', '0007BAAA')[index]
        anchor = np.array([(138069.05048, 138068.95441)[index],
                           float(openings[index]['Y']), (-11722.01645, -11722.01541)[index]])
        scale = (float(openings[1]['Y']) - float(openings[0]['Y']))/256
        for template in left:
            x, ny, z = point(template)
            position = np.array([1536 + (ny + 3072), y - (x + 2752), z-1472])
            offset = position - np.array([1670.93972, y+.51260, 413.4626152])
            middle = abs(offset[1]) < .05
            row = dict(sibling, ref=ref, base='0007904D', status='candidate' if middle else 'outward',
                       w=template['w'], h=template['h'], ref_x='1536.000000000')
            assign(row, 'xyz', position)
            assign(row, 'XYZ', anchor + scale * offset)
            assign(row, ('nx', 'ny', 'NX', 'NY', 'scale'), [1., 0., 1., 0., scale])
            if middle:
                panel = dict(openings[index], **{name: row[name] for name in weather.KEY})
                assign(panel, ('X', 'NX', 'NY'), [anchor[0], 1., 0.])
                street.append(panel)
            added.append(row)

    check(len(added) == 9 and len(set(map(key, added))) == 9, 'Expected nine roof panes')
    rooms.extend(added)
    return added


def generate(data, source, output):
    check(source.resolve() != output.resolve(), 'Use a separate output directory')
    tables = {}
    for name in ('Windows', 'Exterior', 'Sun', 'Shelter'):
        with (source / (name+'.tsv')).open(encoding='utf-8-sig', newline='') as f:
            tables[name] = list(csv.DictReader(f, delimiter='\t'))
    rooms, street = tables['Windows'], tables['Exterior']
    groups = [farmhouse(rooms, street), windhelm(rooms, street)]
    faces = {key(r): r for r in street}
    with tempfile.TemporaryDirectory() as scratch:
        buildings = weather.Buildings(data, Path(scratch))
        buildings.archive.roots = []
        for rows, shell in zip(groups, ['00060784', '0004B715'], strict=True):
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


