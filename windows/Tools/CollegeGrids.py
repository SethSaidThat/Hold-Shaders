# SPDX-License-Identifier: GPL-3.0-or-later
"""Pair the Bards College double lancets with unused arches on SBardsCollege."""

from math import cos, sin


# Interior reference, room normal, local midpoint of the paired street arches.
# Each of the two grids contains 16 lights. The exterior has a single piece
# of glass behind the stone bars at each grid. StreetViews uses the second
# course's inner light to find the center of the corresponding grid.
WALLS = (
    ("0006ABA6", -1,  0, (368.,   800., 263.755)),
    ("0006AD89", -1,  0, (672.,   798., 598.)),
    ("0006AD9F",  0,  1, (812.,  -556., 263.755)),
    ("0006AE59",  0, -1, (-76.,  -556., 263.755)),
    ("0006C904",  0, -1, (-73.965, 52., 598.)),
    ("0006AC03",  1,  0, (672.,  -696., 263.755)),
    ("0006AD64",  0, -1, (810.,  -556., 598.)),
    ("0006AD66",  0, -1, (810.,  -252., 598.)),
    ("0006AD68",  0, -1, (810.,    52., 598.)),
    ("0006ADAD",  1,  0, (368.,  -696., 263.755)),
    ("0006ADB8",  1,  0, ( 64.,  -696., 263.755)),
    ("0006ADBD", -1,  0, ( 64.,   798., 598.)),
    ("0006ADC7", -1,  0, (368.,   798., 598.)),
    ("0006ADE7",  0,  1, (812.,   660., 263.755)),
)


def update(rooms, street):
    """Revise the 144 existing lights, complete the other grids and fit the roof glass."""
    def require(test, detail):
        if not test:
            raise ValueError("Bards College " + detail)

    def point(row, fields):
        return tuple(float(row[k]) for k in fields.split())

    def fields(keys, numbers):
        return {k: f"{v:.7f}" for k, v in zip(keys.split(), numbers, strict=True)}

    groups = {ref: [] for ref, *_ in WALLS}
    for row in rooms:
        if row["cell"] == "00016A0C" and row["ref"] in groups:
            groups[row["ref"]].append(row)
    shell = [r for r in street if r["shell"] == "0003E710"]
    require(len(shell) == 28 and all(r["cell"] == "00016A0C" and r["ref"] not in groups
            and r["base"] == "00037F0C" and r["world"] == "00037EDF" for r in shell),
            "requires the 28 previously surveyed arches")
    template = shell[0]
    ox, oy, oz, yaw = point(template, "shell_x shell_y shell_z shell_rz")
    require(point(template, "shell_rx shell_ry shell_scale") == (0., 0., 1.), "shell changed")
    c, s = cos(yaw), sin(yaw)

    def rotate(x, y):
        return c*x + s*y, c*y - s*x

    # The two room modules are identical and face the same way. The second
    # grid in the end bedroom was skipped by the original projection.
    full, half = groups["0006ABA6"], groups["0006AD89"]
    require(len(full) == 32 and len(half) == 16, "unexpected bedroom layout")
    for axis in ("x", "z", "rx", "ry", "rz", "scale"):
        require(full[0]["ref_"+axis] == half[0]["ref_"+axis], "bedroom transform changed")
    shift = float(half[0]["ref_y"]) - float(full[0]["ref_y"])
    require(shift == 576., "bedroom spacing changed")
    additions = []
    for row in full:
        if float(row["y"]) > float(row["ref_y"]):
            clone = dict(row, ref="0006AD89", ref_y=half[0]["ref_y"],
                         y=f"{float(row['y'])+shift:.7f}")
            additions.append(clone)
    half.extend(additions)

    # Each of these room modules has the same 32 clear lights. Transform
    # their measured positions into the local axes of the placed model.
    # Another module, 6AD6D, is entirely behind two solid bookcases.
    positions = {
        "0006AC03": (64., 32.000030518),
        "0006AD64": (-512., -255.999969482),
        "0006AD66": (-224., -255.999969482),
        "0006AD68": (64., -255.999969482),
        "0006ADAD": (-1440., -1120.),
        "0006ADB8": (-1440., -1408.),
        "0006ADBD": (-1728., -1120.),
        "0006ADC7": (-2336., -832.),
        "0006ADE7": (64., 320.000030518),
    }
    rotations = {(0, 1): 0., (1, 0): 1.570796371, (0, -1): 3.141592741, (-1, 0): 4.712388992}

    def placed(ref, model, position, yaw, front):
        door, linked = ("00016AAA", "00037F41") if front else ("0006AE55", "0006AE6E")
        return dict(ref=ref, base=model, door=door, linked=linked,
                    ref_x=f"{position[0]:.9f}", ref_y=f"{position[1]:.9f}",
                    ref_z=f"{position[2]:.9f}", ref_rx="0.000000000", ref_ry="0.000000000",
                    ref_rz=f"{yaw:.9f}")

    for ref, dx, dy, _ in WALLS:
        if ref not in positions:
            continue
        require(not groups[ref], "duplicate wall " + ref)
        px, py = positions[ref]
        binding = placed(ref, "0006ABB2", (px, py, 288.), rotations[dx, dy], px >= -1120.)
        for row in full:
            across = float(row["ref_y"]) - float(row["y"])
            lamp = row.copy()
            lamp.update(binding)
            lamp.update(fields("x y nx ny", (px+146.84973*dx-across*dy,
                                            py+146.84973*dy+across*dx, dx, dy)))
            groups[ref].append(lamp)
            additions.append(lamp)

    faces, edits = [], []
    for ref, dx, dy, middle in WALLS:
        grid = groups[ref]
        require(len(grid) == 32, "expected two grids at " + ref)
        high = middle[2] == 598.
        width, height, span = (92., 220., 108.) if high else (88., 151.51, 112.)
        # The indoor grid centers are not exactly symmetric about the wall.
        scale = span / 75.98837
        # The interior has a second wing on the same side. The three
        # continuous upstairs pairs use the opposite side of the shell.
        if ref in ("0006AD64", "0006AD66", "0006AD68"):
            nx, ny = rotate(1., 0.)
        else:
            nx, ny = rotate(dy, -dx)
        tx, ty = -ny, nx
        mx, my = rotate(*middle[:2])
        midx, midy, midz = ox+mx, oy+my, oz+middle[2]
        occupied = set()
        for row in grid:
            require(row["status"] == "outward" and row["material"] == "clear"
                    and row["base"] == "0006ABB2" and point(row, "nx ny") == (dx,dy)
                    and float(row["ref_scale"]) == 1., "unexpected wall at " + ref)
            x, y, z = point(row, "x y z")
            rx, ry, rz = point(row, "ref_x ref_y ref_z")
            across = -(x-rx)*dy + (y-ry)*dx
            sign = 1 if across > 0. else -1
            u = across - (37.99982 if sign > 0 else -37.98855)
            v = z-rz-79.2485
            col, course = round(u/14.27178+1.5), round(v/16.05619+1.5)
            require(0 <= col < 4 and 0 <= course < 4 and
                    abs(u-(col-1.5)*14.27178) < .002 and abs(v-(course-1.5)*16.05619) < .002
                    and abs((x-rx)*dx+(y-ry)*dy-146.84973) < .002, "bad light at " + ref)
            occupied.add((sign, col, course))
            px, py = midx + tx*span*.5*sign, midy + ty*span*.5*sign
            projected = fields("X Y Z NX NY scale", (px+tx*u*scale, py+ty*u*scale,
                               midz+v*scale, nx, ny, scale))
            edits.append((row, projected))
            if (col, course) == (2, 1):
                face = template.copy()
                face.update({k: row[k] for k in ("cell", "ref", "x", "y", "z")})
                face.update(fields("X Y Z NX NY W H bias", (px,py,midz,nx,ny,width,height,.85)))
                face.update(style="clear", status="candidate", reason="open",
                            u0="0.0000000", u1="1.0000000")
                for other in shell+faces:
                    qx, qy, qz = point(other, "X Y Z")
                    if abs((qx-px)*nx+(qy-py)*ny) < 5.:
                        require(abs((qx-px)*tx+(qy-py)*ty) >= .5*(width+float(other["W"]))
                                or abs(qz-midz) >= .5*(height+float(other["H"])),
                                "overlapping street arch at " + ref)
                faces.append(face)
        require(len(occupied) == 32, "duplicate light at " + ref)
    require(len(additions) == 304 and len(faces) == 28, "incomplete pairs")

    def attic(binding, center, normal, pitch, plane, face_normal, scale, gable):
        # The two top rooms have square leaded glass on the inside.
        # Their four columns divide between two narrow arches outside.
        dx, dy = normal
        nx, ny = rotate(*face_normal)
        tx, ty = -ny, nx
        wx, wy = rotate(*plane[:2])
        image = ox+wx, oy+wy, oz+plane[2]
        for col in range(4):
            for level in range(4):
                u, v = (col-1.5)*pitch[0], (level-1.5)*pitch[1]
                lamp = full[0].copy()
                lamp.update(binding)
                lamp.update(fields("x y z nx ny w h",
                                   (center[0]-dy*u, center[1]+dx*u, center[2]+v, dx, dy,
                                    pitch[0]-2.10, pitch[1]-2.15)))
                additions.append(lamp)
                projected = fields("X Y Z NX NY scale", (image[0]+tx*u*scale,
                                   image[1]+ty*u*scale, image[2]+v*scale, nx, ny, scale))
                edits.append((lamp, projected))
                if level != 1 or col not in ((1, 2) if gable else (2,)):
                    continue
                delta = (col-1.5)*52.8 if gable else 0.
                width, height = (48.4, 107.58) if gable else (88., 151.51)
                face = template.copy()
                face.update({k: lamp[k] for k in ("cell", "ref", "x", "y", "z")})
                face.update(fields("X Y Z NX NY W H bias", (image[0]+tx*delta, image[1]+ty*delta,
                                   image[2], nx, ny, width, height, .85)))
                face.update(style="clear", status="candidate", reason="open",
                            u0="0.0000000", u1="1.0000000")
                faces.append(face)

    stair = placed("0006AC4B", "0006AD33", (-976., 464.000030518, 576.), 1.570796371, True)
    for sign in (-1, 1):
        attic(stair, (-976.-144.*sign, 746.85, 650.), (0, 1), (15.10, 16.58),
              (812., 356.+56.*sign, 263.755), (1, 0), 1.472, False)
    for ref, pos, angle, mid, dx, plane in (
        ("000E7809", (352., 32.000030518, 576.), 0., (478.848, 31.997, 1003.29), 1,
         (215.993, -708.893, 1164.956)),
        ("000E780B", (-2016., 32., 576.), 3.141592741, (-2142.848, 32.003, 1003.29), -1,
         (215.995, 812.889, 1164.958)),
    ):
        attic(placed(ref, "0006D7CF", pos, angle, True), mid, (dx, 0), (16.5, 18.45),
              plane, (0, -dx), 1.6, True)
    require(len(additions) == 368 and len(faces) == 34, "incomplete upper rooms")
    for row, projection in edits:
        row.update(projection, status="candidate")
    rooms.extend(additions)
    street.extend(faces)
