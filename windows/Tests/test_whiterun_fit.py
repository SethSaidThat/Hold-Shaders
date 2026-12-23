"""Check Belethor's thirteen paired windows against the wall survey and paired tables."""
import csv
from pathlib import Path
import unittest

DATA = Path(__file__).resolve().parents[1] / 'Generated'
CELL = '000165B3'
LOWER = {'0005D210', '0005D20C', '0005D215', '0005D224', '0005D615', '0005D20B', '0005D216'}
UPPER = {'0005D612', '0005D60D', '0005D60C', '0005D60B'}


ROOFS = {'0005D20D', '0005D217'}


def rows(name):
    with (DATA / (name + '.tsv')).open(encoding='ascii', newline='') as stream:
        return [r for r in csv.DictReader(stream, delimiter='\t') if r['cell'] == CELL]


def key(r):
    return tuple(r[k] for k in ('ref', 'x', 'y', 'z'))


class BelethorTest(unittest.TestCase):
    def test_sill_to_head(self):
        # Discovery gives the original glass bounds before the camera calibration.
        measured = {r['ref']: r for r in rows('Discovery')}
        for name in ('Whiterun', 'Windows'):
            inside = rows(name)
            self.assertCountEqual([r['ref'] for r in inside], LOWER | UPPER | (ROOFS if name == "Windows" else set()))
            for row in inside:
                ref = row['ref']
                source = measured[ref]
                self.assertEqual(row['base'], source['base'])
                self.assertAlmostEqual(float(row['w']), float(source['w']), delta=.001)
                z, h = float(row['z']), float(row['h'])
                mid, span = float(source['z']), float(source['h'])
                self.assertAlmostEqual(z + h/2, mid + span/2, delta=.001)
                # The lower camera is one unit below the centre. Only the
                # lower side of its symmetrical quad overlaps the sill.
                self.assertAlmostEqual(z - h/2, mid - span/2 - (2 if ref in LOWER else 0), delta=.001)

    def test_street_and_weather_keys(self):
        inside = rows('Windows')
        for name in ('Sun', 'Shelter'):
            self.assertCountEqual(map(key, rows(name)), map(key, inside))
        # BelethorUpper pairs the painted end lights as well as the front.
        self.assertCountEqual([r['ref'] for r in inside if r['status'] == 'candidate'], ROOFS)
        self.assertCountEqual([r['ref'] for r in inside if r['status'] == 'verified'], LOWER | UPPER)
        self.assertCountEqual(map(key, rows('Whiterun')), [key(r) for r in inside if r['ref'] not in ROOFS])
        for entry in rows('Exterior'):
            if entry['ref'] in ROOFS:
                self.assertEqual(entry['reason'], 'open')
                self.assertEqual((float(entry['u0']), float(entry['u1'])), (0., 1.))
                self.assertEqual(entry['base'], '0001BF78')
        expected = [key(r) for r in inside for _ in range(3 if r['ref'] in UPPER else 1)]
        self.assertCountEqual([key(r) for r in rows('Exterior') if r['status'] == 'candidate'], expected)


if __name__ == '__main__':
    unittest.main()

