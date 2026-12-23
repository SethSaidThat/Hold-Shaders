"""Refresh Severio Pelagia's ten windows without rebaking other cells."""
import argparse
from pathlib import Path
import sys
import tempfile

import BuildWindows
import CityWindows
import WindowCoverage
import WindowExterior
import WindowShelter as shelter
import WindowSun

CELL = '00036ED5'


def key(row):
    return tuple(row[k] for k in shelter.KEY)


def replace_cell(path, records):
    """Preserve row order, number formatting and other buildings verbatim."""
    lines = path.read_bytes().splitlines(keepends=True)
    columns = lines[0].decode('ascii').strip().split('\t')
    indexes = [i for i, line in enumerate(lines) if line.startswith((CELL + '\t').encode())]
    if not indexes or indexes != list(range(indexes[0], indexes[-1] + 1)):
        raise ValueError(f'Expected one contiguous group for {CELL} in {path.name}')
    eol = b'\r\n' if lines[0].endswith(b'\r\n') else b'\n'
    update = [('\t'.join(r.get(k, '') for k in columns)).encode('ascii') + eol for r in records]
    lines[indexes[0]:indexes[-1] + 1] = update
    return b''.join(lines)


def measure(buildings, folder):
    discovery = [r for r in shelter.read_table(folder / 'Discovery.tsv') if r['cell'] == CELL]
    fits = sorted(CityWindows.matches(buildings, discovery), key=key)
    rooms = [dict(zip(BuildWindows.HEADER, row, strict=True))
             for row in BuildWindows.build(folder, fits) if row[0] == CELL]
    exterior = [dict(zip(WindowExterior.HEADER, row, strict=True))
                for row in WindowExterior.measure(buildings, rooms, {WindowExterior.key(r): r for r in fits})]
    if len(fits) != 10 or len(rooms) != 10 or len(exterior) != 10 or any(
            r['reason'] != 'open' for r in exterior):
        raise ValueError("Expected ten unobstructed exterior panes at Severio's house")

    buildings.fits = {key(r): r for r in fits}
    roofs = buildings.nearby(rooms)
    lo, hi = roofs.min(axis=1), roofs.max(axis=1)
    scene, meshes, origin = WindowSun.geometry(buildings, rooms)
    sunlight, exposure = [], []
    for row in rooms:
        opening = buildings.aperture(row)
        weather = shelter.measure(roofs, lo, hi, opening)
        mask = WindowSun.visibility(scene, origin, opening, row['material'])
        sunlight.append(dict(zip(shelter.KEY + ['visibility'], [*key(row), mask], strict=True)))
        exposure.append(dict(zip(shelter.HEADER, [*key(row), *weather], strict=True)))
    if buildings.missing:
        raise ValueError(f'Missing meshes: {sorted(buildings.missing)}')
    return {'Additional': fits, 'Windows': rooms, 'Exterior': exterior, 'Sun': sunlight, 'Shelter': exposure}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data', type=Path, required=True)
    parser.add_argument('--pynifly', type=Path)
    parser.add_argument('--folder', type=Path, default=shelter.GENERATED)
    args = parser.parse_args()
    if args.pynifly:
        sys.path.insert(0, str(args.pynifly.resolve()))
    with tempfile.TemporaryDirectory() as tmp:
        tables = measure(shelter.Buildings(args.data, Path(tmp)), args.folder)
    changes = {args.folder / (name + '.tsv'): rows for name, rows in tables.items()}
    updates = {path: replace_cell(path, rows) for path, rows in changes.items()}
    for path, data in updates.items():
        if data != path.read_bytes():
            path.write_bytes(data)
            print('Updated', path.name)
    report = WindowCoverage.report(args.folder)
    (args.folder / 'Coverage.md').write_text(report, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
