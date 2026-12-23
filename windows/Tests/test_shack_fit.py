"""Check the exposed Whiterun shack panes and their room and weather mappings."""
import csv
import unittest
from pathlib import Path

DATA = Path(__file__).resolve().parents[1] / 'Generated'
HOUSES = {'000165AC': '00021E84', '000165AD': '00021EB1', '000165AE': '00021E83'}


def rows(name):
    with (DATA / (name + '.tsv')).open(encoding='ascii', newline='') as stream:
        return [r for r in csv.DictReader(stream, delimiter='\t') if r['cell'] in HOUSES]


def key(r):
    return tuple(r[k] for k in ('cell', 'ref', 'x', 'y', 'z'))


class ShackTest(unittest.TestCase):
    def test_street_glass(self):
        # WRHouseShack01 has two slightly different widths on its six faces.
        outside = rows('Exterior')
        for cell, shell in HOUSES.items():
            panes = [r for r in outside if r['cell'] == cell]
            self.assertEqual(len(panes), 6)
            self.assertEqual(len({(r['X'], r['Y'], r['Z']) for r in panes}), 6)
            self.assertEqual(sorted(round(float(r['W']), 3) for r in panes),
                             [60.543] * 4 + [60.546] * 2)
            for pane in panes:
                self.assertEqual((pane['shell'], pane['base'], pane['status']),
                                 (shell, '00021EB2', 'candidate'))
                self.assertAlmostEqual(float(pane['H']), 35.6926422, places=5)
                self.assertEqual(pane['reason'], 'open')

    def test_mapping(self):
        inside = {key(r): r for r in rows('Windows')}
        self.assertEqual(len(inside), 18)
        for name in ('Exterior', 'Additional', 'Sun', 'Shelter'):
            self.assertCountEqual(map(key, rows(name)), inside.keys())
        fits = {key(r): r for r in rows('Additional')}
        for pane in rows('Exterior'):
            room, fit = inside[key(pane)], fits[key(pane)]
            for coord in ('X', 'Y', 'Z', 'NX', 'NY'):
                self.assertAlmostEqual(float(pane[coord]), float(room[coord]), places=5)
            self.assertEqual(fit['exteriorW'], pane['W'])
            self.assertEqual(fit['exteriorH'], pane['H'])
            self.assertAlmostEqual(float(room['scale']) * float(room['h']), float(pane['H']), places=4)


if __name__ == '__main__':
    unittest.main()
