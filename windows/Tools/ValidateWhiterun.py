"""Validate Dragonsreach and Temple tables against the original data and measured shapes.

Usage: python ValidateWhiterun.py <original tables> <RemeasureWhiterun output>
The script writes view positions in the output directory. They use the unmodified
stock references. Cameras look normally into the aperture from a measured offset.
"""
import argparse
import csv
from collections import Counter, defaultdict
from math import atan2, degrees, dist, hypot, isclose
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("before", type=Path)
parser.add_argument("out", type=Path)
args = parser.parse_args()
if not __debug__:
    parser.error("Run with assertions enabled.")


def read(folder, stem):
    with (folder / (stem + ".tsv")).open(encoding="utf-8-sig", newline="") as fp:
        return list(csv.DictReader(fp, delimiter="\t"))


def key(row):
    return tuple(row[k] for k in ("cell", "ref", "x", "y", "z"))


def point(row, keys="xyz"):
    return tuple(float(row[k]) for k in keys)


def camera(row, st):
    x, y, z = point(row, "XYZ" if st else "xyz")
    dx, dy = point(row, ("NX", "NY") if st else ("nx", "ny"))
    if st:
        delta = float(row["front"])
    else:
        dx, dy = -dx, -dy
        delta = float(row["h"]) * .9
    return dict(
        cell=row["cell"],
        ref=row["ref"],
        shell=row.get("shell", ""),
        x=f"{x + delta * dx:.2f}", y=f"{y + delta * dy:.2f}", z=f"{z:.2f}",
        yaw=f"{degrees(atan2(-dx, -dy)) % 360:.3f}",
        dist=f"{delta:.2f}",
        target_x=f"{x:.2f}", target_y=f"{y:.2f}", target_z=f"{z:.2f}",
    )


def close_pair(x, y):
    return dist(x, y) < .015


def match(panels, ref, base, center, normal):
    checks = [p for p in panels if p["ref"] == ref and p["base"] == base
              and close_pair(center, point(p)) and close_pair(normal, point(p, ("nx", "ny")))]
    assert len(checks) == 1, (len(checks), ref, base, center, normal)
    panels.remove(checks[0])
    return checks[0]


rooms = {"000165A3": 26, "00080C6A": 21, "000165A7": 86}
shells = {"00056ABF": 10, "00056AC0": 20, "0008FC42": 22, "00056AC2": 8, "00051926": 86}
panels = read(args.out, "physical-room")
walls = read(args.out, "physical-street")
active = {}
for name in ("Windows", "Exterior", "Sun", "Shelter"):
    rows = read(args.out / "Stock", name)
    prior = read(args.before, name)
    affected = [r for r in rows if r["cell"] in rooms]
    before = sum(r["cell"] in rooms for r in prior)
    assert [r for r in rows if r["cell"] not in rooms] == [r for r in prior if r["cell"] not in rooms]
    assert affected == read(args.out, name + "-subset")
    print(f"{name} {before} -> {len(affected)}. {len(rows)-len(affected)} other rows unchanged.")
    active[name] = affected

inner = active["Windows"]
outer = active["Exterior"]
assert Counter(r["cell"] for r in inner) == rooms
assert Counter(r["shell"] for r in outer) == shells
matches = defaultdict(list)
for r in outer:
    matches[key(r)].append(r)
assert Counter(map(len, matches.values())) == {1: 120, 2: 13}
assert set(matches) == set(map(key, inner))
assert all(Counter(map(key, inner)) == Counter(map(key, active[n])) for n in ("Sun", "Shelter"))
assert all(len(r["visibility"]) == 13 * 17 and int(r["visibility"], 16) >= 0 for r in active["Sun"])
assert all(0 <= float(r[k]) <= 1 for r in active["Shelter"] for k in ("rain", "snow"))
for row in active["Shelter"]:
    assert row["shell"] == matches[key(row)][0]["shell"]
for r in inner:
    temple = r["cell"] == "000165A7"
    transom = r["ref"] in ("00073C00", "00073C02")
    assert r["status"] == "candidate" and r["material"] == "diamond"
    x, y, z = point(r)
    dx, dy = point(r, ("nx", "ny"))
    assert isclose(hypot(dx, dy), 1., abs_tol=1.e-4)
    center = (x + 1.15*dx, y + 1.15*dy, z + (5 if temple and not transom else 0))
    p = match(panels, r["ref"], r["base"], center, (dx, dy))
    assert close_pair(point(r, ("w", "h")), (128, 22) if transom else (44, 60) if temple else (float(p["w"])-.8, float(p["h"])-1))
    s = matches[key(r)][0]
    X, Y, Z = point(s, "XYZ")
    assert close_pair(point(r, "XYZ"), (X, Y, Z+(4 if temple and not transom else 0)))
    assert close_pair(point(r, ("NX", "NY")), point(s, ("NX", "NY")))
    assert isclose(float(r["scale"]), float(s["H"]) / float(r["h"]), abs_tol=1.e-4)
assert not panels
for r in outer:
    assert r["status"] == "candidate" and r["style"] == "diamond" and r["reason"] == "open"
    assert point(r, ("u0", "u1")) == (0., 1.)
    temple = r["cell"] == "000165A7"
    transom = r["ref"] in ("00073C00", "00073C02")
    X, Y, Z = point(r, "XYZ")
    normal = point(r, ("NX", "NY"))
    assert isclose(hypot(*normal), 1., abs_tol=1.e-4)
    p = match(walls, r["shell"], r["base"], (X, Y, Z+(4 if temple and not transom else 0)), normal)
    assert close_pair(point(r, ("W", "H")), (128, 22) if transom else (32, 52) if temple else (float(p["w"])-1.6, float(p["h"])-2))
assert not walls
approach = read(args.out, "approach")
assert len(approach) == len(outer)
for source, ray in zip(sorted(outer, key=lambda r: r["cell"]), approach):
    assert all(ray[k] == v for k, v in source.items())
    assert ray["access"] == "open" and float(ray["clear"]) > 100
    assert 0 < float(ray["front"]) < float(ray["clear"])

for rows, label in ((approach, "street"), (inner, "room")):
    views = [camera(r, label == "street") for r in rows]
    with (args.out / f"{label}-views.tsv").open("w", encoding="ascii", newline="") as fp:
        writer = csv.DictWriter(fp, list(views[0]), delimiter="\t", lineterminator="\n")
        writer.writeheader()
        writer.writerows(views)
print("Verified 133 indoor and 146 exterior apertures, 13 distinct extra exterior spans.")

