# SPDX-License-Identifier: GPL-3.0-or-later
"""Complete the smithy and correct the sightline at Viola's north wall."""
import csv
import argparse
from pathlib import Path

from ExtraWind import generate

# The shell has one opening at each of these dormers. Only project the
# remaining indoor lights. Keep their spacing within the recessed planes of 7D137.
SMITHY = (
    (0x7D135, 0x7904D, 0x7D137, 0x383C2, .90, 26.30, 45.60, (-1., 0., 0.), (
        ((1145.06028, -4416.51260, 736.876), (132262.000, 36979.156, -11587.399)),
        ((1145.06028, -4375.37597, 736.778), (132262.000, 37016.179, -11587.500)),
    )),
    (0x7D139, 0x7904D, 0x7D137, 0x383C2, .90, 26.30, 45.60, (-1., 0., 0.), (
        ((1145.06534, -5479.86507, 736.853), (132262.000, 36022.139, -11587.420)),
    )),
)


def adjust_view(output):
    # The end of the stone return leaves the bottom right of this bank
    # looking under the city. Move all three camera origins together.
    # Keep the physical exterior glass and weather at the actual facade.
    path = output / 'Windows.tsv'
    with path.open(encoding='utf-8-sig', newline='') as stream:
        rooms = list(csv.DictReader(stream, delimiter='\t'))
    bank = [p for p in rooms if p['cell'] == '00016779' and p['ref'] == '000DA26A']
    if len(bank) != 3 or any(r['base'] != '0007903A' or r['status'] != 'candidate'
                            or not 133203. < float(r['X']) < 133260.
                            or abs(float(r['NY']) - 1.) > .001 for r in bank):
        raise ValueError("Unexpected north wall at Viola's house")
    for row in bank:
        row['X'] = f"{float(row['X']) - 80.:.7f}"
    with path.open('w', encoding='utf-8', newline='') as stream:
        writer = csv.DictWriter(stream, rooms[0].keys(), delimiter='\t', lineterminator='\n')
        writer.writeheader()
        writer.writerows(rooms)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('data', 'source', 'output'):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    generate(args.data, args.source, args.output, SMITHY)
    adjust_view(args.output)
