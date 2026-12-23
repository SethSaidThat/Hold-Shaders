"""Build the live view table from measured panes and calibrated Whiterun anchors."""
from pathlib import Path
from collections import Counter
import argparse
import csv
import math

GENERATED = Path(__file__).resolve().parents[1] / 'Generated'
COLUMNS = 'cell door linked ref base x y z nx ny w h X Y Z NX NY scale status'.split()
PLACEMENT = 'x y z rx ry rz scale'.split()
HEADER = COLUMNS + ['material'] + ['ref_' + key for key in PLACEMENT] + ['editor']
CHECKED_SHOPS = {'000165B3', '000165B6'}


def read(path):
    with path.open(encoding='utf-8-sig', newline='') as stream:
        yield from csv.DictReader(stream, delimiter='\t')


def material(row):
    if row['status'] != 'candidate' or row['flags'] != 'ok':
        return None
    if not 0 <= float(row['residual']) <= 60 or abs(float(row['scale']) - 1) >= .001:
        return None
    w, h = float(row['w']), float(row['h'])
    if row['texture'] == 'farmwindowinterior01.dds':
        if 38 <= h <= 46.1 and min(abs(w-n) for n in (40, 43, 44, 54)) <= .1:
            return 'sash'
    if row['texture'] == 'riftenwindows02.dds' and abs(h-38) < .1 and abs(w-30.667) < .1:
        return 'clear'
    return None


def behind_inn_roof(row):
    # The lower sashes at |y|=931 look out from the bedroom wings. Only
    # the high row over their roofs, at |y|=253, must remain painted.
    return (row['cell'] == '000133C6' and abs(float(row['ny'])) > .99
            and -1060 <= float(row['x']) <= -730 and abs(float(row['y'])) < 300)


def build(folder, additional=None):
    placements = {}
    for row in read(folder / 'Placements.tsv'):
        ref = row['ref']
        if ref in placements or not 0 < int(ref, 16) < 0x1000000:
            raise ValueError(f'Invalid or duplicate reference {ref}')
        if not all(math.isfinite(float(row[k])) for k in PLACEMENT) or not 0 < float(row['scale']) < 32:
            raise ValueError(f'Invalid reference transform {ref}')
        placements[ref] = row
    discovery = list(read(folder / 'Discovery.tsv'))
    rooms = {row['cell']: row['editor'] for row in discovery}
    custom = list(read(folder / 'Whiterun.tsv'))
    curated = {row['cell'] for row in custom}
    seen = set()
    if additional is None:
        path = folder / 'Additional.tsv'
        additional = list(read(path)) if path.exists() else []
    for row in custom + discovery + list(additional):
        if behind_inn_roof(row):
            continue
        if 'material' in row:
            if row['status'] not in ('candidate', 'outward') or row['material'] not in ('clear', 'diamond', 'sash'):
                raise ValueError(f"Invalid supplemental pane {row['ref']}")
            style = row['material']
        elif row['status'] == 'skip':
            continue
        elif 'texture' in row:
            if row['cell'] in curated:
                continue
            style = material(row)
            if not style:
                continue
            # Bias in toward the room. The original mesh still occludes the
            # live image if it is behind the painted glass, even by a fraction.
            for axis in 'xy':
                row[axis] = f"{float(row[axis])-float(row['n'+axis])*1.15:.5f}"
            if style == 'clear':
                for axis in 'wh':
                    row[axis] = f"{float(row[axis])-5:.5f}"
        else:
            style = 'diamond'
            if row['cell'] in CHECKED_SHOPS:
                row['status'] = 'verified'
        placement = placements[row['ref']]
        key = (row['cell'], row['ref'], *(round(float(row[a]), 1) for a in 'xyz'))
        if key in seen or any(not 0 < int(row[k], 16) < 0x1000000 for k in COLUMNS[:5]):
            raise ValueError(f'Unexpected placement {key}')
        seen.add(key)
        if not all(math.isfinite(float(row[k])) for k in COLUMNS[5:-1]):
            raise ValueError(f'Nonfinite data for {key}')
        if not (all(2 < float(row[k]) < 1024 for k in 'wh') and .2 < float(row['scale']) < 4 and
                all(abs(math.hypot(float(row[a]), float(row[b]))-1) < .00002
                    for a, b in (('nx','ny'), ('NX','NY')))):
            raise ValueError(f'Invalid pane geometry for {key}')
        yield [row[k] for k in COLUMNS] + [style] + [placement[k] for k in PLACEMENT] + [rooms[row['cell']]]


def write(folder, output):
    rows = list(build(folder))
    if not rows:
        raise ValueError('No valid views')
    with output.open('w', encoding='ascii', newline='') as stream:
        writer = csv.writer(stream, delimiter='\t', lineterminator='\n')
        writer.writerow(HEADER)
        writer.writerows(rows)
    print(len(rows), 'panes in', len({r[0] for r in rows}), 'interiors')
    print(dict(Counter(r[19] for r in rows)), dict(Counter(r[18] for r in rows)))


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--folder', type=Path, default=GENERATED)
    cli.add_argument('--output', type=Path, default=GENERATED/'Windows.tsv')
    args = cli.parse_args()
    write(args.folder, args.output)
