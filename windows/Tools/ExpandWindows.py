"""Resolve additional Skyrim.esm window pairs and interior-only street views."""
import argparse
from collections import Counter
import csv
from pathlib import Path
import sys
import tempfile

import BluePalace
import BuildWindows as live
import CapitalWindows
import CityWindows
import HighHrothgar
import OutwardWindows
import RuralWindows
import WindowShelter as weather
from FindWindows import HEADER

COLUMNS = [*HEADER, 'exteriorW', 'exteriorH', 'exteriorDZ', 'exteriorBias', 'material']


def additions(buildings, folder):
    discovery = weather.read_table(folder / 'Discovery.tsv')
    # The monastery's glass crosses kit boundaries. Do not also match
    # the individual half panes to the stone trim around each recess.
    gallery = list(HighHrothgar.matches(buildings, discovery))
    foyer = list(BluePalace.matches(buildings, discovery))
    discovery = [r for r in discovery if r['cell'] != HighHrothgar.CELL
                 and not (r['cell'] == BluePalace.CELL and r['ref'] in BluePalace.FOYER)]
    baseline = [dict(zip(live.HEADER, r)) for r in live.build(folder, [])]
    lookup = {tuple(r[k] for k in ('cell','ref','X','Y','Z')): r for r in discovery if live.material(r)}
    pairs = []
    for r in baseline:
        if r['material'] != 'diamond':
            source = lookup[tuple(r[k] for k in ('cell','ref','X','Y','Z'))]
            pairs.append(dict(r, exteriorRef=source['exteriorRef']))
    result = list(RuralWindows.matches(discovery, buildings=buildings))
    result.extend(CityWindows.matches(buildings, discovery))
    result.extend(CapitalWindows.matches(buildings, discovery))
    projected = list(OutwardWindows.matches(buildings, discovery, pairs + result))
    OutwardWindows.pair_street(buildings, projected, pairs + result)
    result.extend(projected)
    result.extend(gallery)
    result.extend(foyer)
    return sorted(result, key=lambda r: tuple(r[k] for k in weather.KEY))


def write(buildings, folder, path):
    rows = additions(buildings, folder)
    list(live.build(folder, rows))  # reject invalid placement data before replacing a table
    with path.open('w', encoding='ascii', newline='') as stream:
        output = csv.DictWriter(stream, fieldnames=COLUMNS, delimiter='\t', lineterminator='\n')
        output.writeheader()
        output.writerows(rows)
    print('Supplemental views', Counter(r['status'] for r in rows), flush=True)
    return rows


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--data', type=Path, required=True)
    cli.add_argument('--pynifly', type=Path)
    cli.add_argument('--folder', type=Path, default=weather.GENERATED)
    args = cli.parse_args()
    if args.pynifly:
        sys.path.insert(0, str(args.pynifly.resolve()))
    with tempfile.TemporaryDirectory() as tmp:
        buildings = weather.Buildings(args.data, Path(tmp))
        write(buildings, args.folder, args.folder/'Additional.tsv')


if __name__ == '__main__':
    main()
