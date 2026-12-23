"""Check the Blue Palace upper entrance against surveyed glass."""
import csv
import math
from pathlib import Path
import unittest

DATA = Path(__file__).resolve().parents[1] / 'Generated'
CELL = '00016A04'
FRONT = ('0006CE0C', '0006CD36', '0006CD35')
SIDE = {'0006CDAA', '0006D7FC', '0006D804', '0006D806'}


def rows(name):
    with (DATA / (name + '.tsv')).open(encoding='ascii', newline='') as stream:
        return [r for r in csv.DictReader(stream, delimiter='\t') if r['cell'] == CELL]


def point(row, axes):
    return tuple(float(row[k]) for k in axes)


class BluePalaceTest(unittest.TestCase):
    def setUp(self):
        panes = [r for r in rows('Windows') if r['ref'] in FRONT]
        self.assertCountEqual((r['ref'] for r in panes), FRONT)
        self.windows = {r['ref']: r for r in panes}

    def test_panes_fit_the_interior(self):
        discovery = {r['ref']: r for r in rows('Discovery') if r['ref'] in FRONT}
        self.assertEqual(set(discovery), set(FRONT))
        for ref, row in self.windows.items():
            measured = discovery[ref]
            self.assertEqual(row['base'], '0006D728')
            self.assertEqual((row['door'], row['linked']), ('00016B2A', '00037F60'))
            self.assertEqual(row['material'], 'clear')
            for k in 'xy':
                self.assertAlmostEqual(float(row[k]), float(measured[k])-1.15*float(measured['n'+k]))
            self.assertAlmostEqual(float(row['z']), float(measured['z']))
            for k, margin in (('w', 6.), ('h', 8.)):
                self.assertAlmostEqual(float(row[k]), float(measured[k])-margin)

    def test_only_real_exterior_panes_are_paired(self):
        exterior = [r for r in rows('Exterior') if r['status'] == 'candidate']
        self.assertTrue(SIDE <= {r['ref'] for r in exterior})
        front = [r for r in exterior if r['ref'] in FRONT]
        self.assertCountEqual([r['ref'] for r in front], FRONT[::2])
        for row in front:
            self.assertEqual((row['shell'], row['base']), ('000801E3', '0002E4D0'))
            self.assertEqual(row['reason'], 'open')
            inside = self.windows[row['ref']]
            self.assertEqual(inside['status'], 'candidate')
            self.assertEqual(point(row, 'XYZ'), point(inside, 'XYZ'))
            dx, dy, dz = (float(row[k])-float(row['shell_'+k.lower()]) for k in 'XYZ')
            c, s = math.cos(float(row['shell_rz'])), math.sin(float(row['shell_rz']))
            local = (dx*c-dy*s, dx*s+dy*c, dz)
            y = 456 if row['ref'] == FRONT[0] else -456
            self.assertLess(math.dist(local, (920., y, -173.)), .01)
            self.assertLess(math.dist(point(row, ('NX', 'NY')), (-c, s)), .001)

    def test_middle_clears_projecting_entrance(self):
        left, center, right = (self.windows[ref] for ref in FRONT)
        self.assertEqual(center['status'], 'outward')
        for axis in 'xyz':
            self.assertAlmostEqual(float(center[axis]), (float(left[axis])+float(right[axis]))/2, places=5)
        # In shell coordinates the main wall is x=920. The separate
        # vestibule is at x=768 and its exterior glazing is at x=-152.
        back = tuple((a+b)/2 for a, b in zip(point(left,'XYZ'),point(right,'XYZ')))
        # RemeasureUpperPalace moves the upper center past the measured
        # 48-unit lip, with two units of margin and a 13-unit clip plane.
        projection = 304 + 48 + 2 - 13
        expected = tuple(p + projection*n for p, n in zip(back, (*point(center, ('NX','NY')), 0.)))
        self.assertLess(math.dist(point(center,'XYZ'),expected), .1)
        scale = math.dist(point(left, 'XYZ'), point(right, 'XYZ')) / math.dist(point(left, 'xyz'), point(right, 'xyz'))
        self.assertLess(scale, 1.6)
        self.assertAlmostEqual(float(center['scale']), scale, places=6)

    def test_weather_and_sun_use_room_keys(self):
        def key(r):
            return tuple(r[k] for k in ('ref', 'x', 'y', 'z'))

        for name in ('Additional', 'Shelter', 'Sun'):
            subset = [r for r in rows(name) if r['ref'] in FRONT]
            self.assertCountEqual(map(key, subset), map(key, self.windows.values()))
            for r in subset:
                if name == 'Shelter':
                    self.assertEqual(r['shell'], '00090E68' if r['ref']==FRONT[1] else '000801E3')
                    for k in ('rain', 'snow'):
                        self.assertTrue(0 < float(r[k]) < 1)
                if name == 'Sun':
                    self.assertRegex(r['visibility'], r'^[0-9A-F]{221}$')
                    self.assertGreater(len(set(r['visibility'])), 1)


if __name__ == '__main__':
    unittest.main()

