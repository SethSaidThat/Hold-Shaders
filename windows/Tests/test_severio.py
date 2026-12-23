"""Severio Pelagia's side and rear arches, measured on WRHouseGreyMane01."""
import csv
import math
from pathlib import Path
import unittest

DATA = Path(__file__).resolve().parents[1] / 'Generated'
CELL = '00036ED5'
REAR = {'0003EFCF': (23637.088, -6318.836), '0003EFD0': (23822.546, -6368.529)}
# Maximum signed distance of the original glass from each upright pane.
FRONT = {'0003EF5A': .771, '0003EFCC': .775, '0003EFCD': .775, '0003EFCE': .771,
         '0003EFCF': 2.762, '0003EFD0': 2.762}


def rows(name):
    with (DATA / (name + '.tsv')).open(encoding='ascii', newline='') as stream:
        return [r for r in csv.DictReader(stream, delimiter='\t') if r['cell'] == CELL]


def key(row):
    return tuple(row[k] for k in ('ref', 'x', 'y', 'z'))


class SeverioTest(unittest.TestCase):
    def test_ten_paired_sections(self):
        rooms = rows('Windows')
        self.assertEqual(len(rooms), 10)
        self.assertTrue(all(r['status'] == 'candidate' and r['material'] == 'diamond'
                            and r['door'] == '00036EEF' and r['linked'] == '0001A6F6' for r in rooms))
        expected = {key(r) for r in rooms}
        self.assertEqual(len(expected), 10)
        for name in ('Additional', 'Exterior', 'Sun', 'Shelter'):
            self.assertCountEqual([key(r) for r in rows(name)], expected)
        for r in rows('Exterior'):
            self.assertEqual((r['world'], r['shell'], r['base']), ('0001A26F', '00028E18', '00028E17'))
            self.assertEqual((r['style'], r['reason'], r['status']), ('diamond', 'open', 'candidate'))

    def test_arch_clearance(self):
        faces = {r['ref']: r for r in rows('Exterior') if r['ref'] in FRONT}
        self.assertEqual(faces.keys(), FRONT.keys())
        for ref, face in faces.items():
            self.assertAlmostEqual(float(face['bias']) - FRONT[ref], .75, delta=.01)
            self.assertAlmostEqual(float(face['W']), 38.27, delta=.03)
            self.assertEqual(float(face['H']), 77.)
            self.assertEqual((float(face['u0']), float(face['u1'])), (0., 1.))
        # The thin lancets beside the door still sit at their original inset.
        small = [r for r in rows('Exterior') if r['ref'] in ('0003EE87', '0003EEAB')]
        self.assertEqual(len(small), 4)
        self.assertTrue(all(float(r['bias']) == .9 for r in small))

    def test_rear_anchors_and_weather(self):
        rooms = {r['ref']: r for r in rows('Windows')}
        exterior = {r['ref']: r for r in rows('Exterior')}
        shelter = {r['ref']: r for r in rows('Shelter')}
        sun = {r['ref']: r for r in rows('Sun')}
        for ref, xy in REAR.items():
            room, face = rooms[ref], exterior[ref]
            for r in (room, face):
                self.assertLess(math.dist((float(r['X']), float(r['Y'])), xy), .01)
                self.assertAlmostEqual(float(r['NX']), .26294, delta=.0001)
                self.assertAlmostEqual(float(r['NY']), .96481, delta=.0001)
            self.assertAlmostEqual(float(face['Z']), -3099.942, delta=.01)
            self.assertAlmostEqual(float(room['scale']) * float(room['h']), float(face['H']), delta=.001)
            self.assertEqual(shelter[ref]['cover'], 'eave')
            self.assertEqual(shelter[ref]['shell'], '00028E18')
            self.assertAlmostEqual(float(shelter[ref]['rain']), .668, delta=.01)
            self.assertAlmostEqual(float(shelter[ref]['snow']), .761, delta=.01)
            self.assertRegex(sun[ref]['visibility'], r'^[0-9A-F]{221}$')
            self.assertGreater(len(set(sun[ref]['visibility'])), 1)


if __name__ == '__main__':
    unittest.main()
