"""Regression checks for the High Hrothgar hall and courtyard."""
import csv
from pathlib import Path
import unittest

DATA = Path(__file__).resolve().parents[1] / 'Generated'


def rows(name):
    with (DATA / (name + '.tsv')).open(encoding='ascii', newline='') as f:
        return [r for r in csv.DictReader(f, delimiter='\t') if r['cell'] == '00087764']


def key(row):
    return tuple(row[k] for k in ('ref', 'x', 'y', 'z'))


class HighHrothgarTest(unittest.TestCase):
    def test_corner_has_one_view_when_moving(self):
        corner = [r for r in rows('Windows') if r['ref'] == '0009AA11']
        self.assertEqual(len(corner), 2)

        def camera(r, x, y):
            nx, ny, ox, oy = (float(r[k]) for k in ('nx', 'ny', 'NX', 'NY'))
            c, s = nx * ox + ny * oy, nx * oy - ny * ox
            dx, dy = x - float(r['x']), y - float(r['y'])
            return (float(r['X']) + c * dx - s * dy, float(r['Y']) + s * dx + c * dy)

        for eye in [(-2651, -500), (-2800, -415), (-2450, -610)]:
            left, right = (camera(r, *eye) for r in corner)
            for a, b in zip(left, right):
                self.assertAlmostEqual(a, b, delta=.01)

    def test_gallery(self):
        gallery = [r for r in rows('Windows') if abs(float(r['z']) + 640) < 1]
        front = [r for r in gallery if float(r['ny']) > 0]
        self.assertEqual(len(gallery), 12)
        self.assertEqual(len(front), 10)
        self.assertEqual(sum(r['status'] == 'candidate' for r in front), 4)
        self.assertTrue(all((float(r['w']), float(r['h'])) == (60, 122) for r in gallery))
        # No view through the boarded lower section on the back wall.
        self.assertEqual({round(float(r['x'])) for r in gallery if float(r['ny']) < 0},
                         {-1888, -2400})
        by_x = {round(float(r['x'])): r for r in front}
        self.assertEqual(set(by_x), {-3552, -3109, -2666, -2400, -1888, -1376,
                                     1056, 1568, 2080, 2592})
        # Each side of the bent gallery has a different physical entrance.
        self.assertNotEqual(by_x[1568]['door'], by_x[-1376]['door'])
        self.assertEqual(by_x[-1888]['door'], by_x[-1376]['door'])
        self.assertAlmostEqual(float(by_x[-1888]['Y']) - float(by_x[-1376]['Y']), 512, delta=.01)
        self.assertTrue(all(abs(float(by_x[x]['y']) - 150.85) < .01
                            for x in (1056, 1568, 2080, 2592)))

    def test_upper_views_clear_stone_and_keep_exterior_glass(self):
        street = {key(r): r for r in rows('Exterior')}
        shifts = {'0009AA18': 68., '0009DAF4': 60., '0009AA06': 68., '000A560F': 68.}
        for r in rows('Windows'):
            if r['ref'] in shifts:
                face = street[key(r)]
                shift = shifts.pop(r['ref'])
                for axis in 'XY':
                    self.assertAlmostEqual(float(r[axis]) - float(face[axis]),
                                           shift * float(face['N'+axis]), delta=.02)
        self.assertFalse(shifts)
        halves = sorted((r for r in rows('Windows') if r['ref'] == '0009AA11'),
                        key=lambda r: float(r['x']), reverse=True)
        def edge(r, sign):
            reach = sign * float(r['w']) / 2
            return (float(r['x']) - reach * float(r['ny']), float(r['y']) + reach * float(r['nx']))
        for a, b in zip(edge(halves[0], 1), edge(halves[1], -1)):
            self.assertAlmostEqual(a, b, delta=.4)

    def test_recesses_and_weather(self):
        inside = rows('Windows')
        self.assertEqual(len(inside), 20)
        expected = {key(r) for r in inside if r['status'] == 'candidate'}
        street = rows('Exterior')
        self.assertEqual(len(street), 12)
        self.assertEqual({key(r) for r in street}, expected)
        self.assertTrue(all(r['reason'] == 'open' and r['shell'] == '0008118D'
                            and r['status'] == 'candidate' for r in street))
        lower = [r for r in street if float(r['NX']) > 0 and float(r['Z']) < 23800]
        sites = {(round(float(r['X'])), round(float(r['Y']))) for r in lower}
        self.assertEqual(sites, {(53792, -35200), (53792, -34688),
                                 (53792, -36992), (54199, -33815)})
        for r in street:
            self.assertAlmostEqual(float(r['W']), 60, delta=.01)
            self.assertIn(float(r['H']), (58, 122))
        for table in ('Sun', 'Shelter'):
            values = rows(table)
            self.assertEqual(len(values), len(inside))
            self.assertEqual({key(r) for r in values}, {key(r) for r in inside})
        self.assertTrue(all(len(r['visibility']) == 221 for r in rows('Sun')))
        self.assertTrue(all(r['shell'] == '0008118D' for r in rows('Shelter')))


if __name__ == '__main__':
    unittest.main()

