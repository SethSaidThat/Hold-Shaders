# SPDX-License-Identifier: GPL-3.0-or-later
"""Match Hjerim's upper and lower three-light banks in physical wall order."""

# Sash centres and full glass bounds on WHHjerim1:63, transformed into
# WindhelmWorld. Each bank is ordered along increasing room X (south wall)
# or increasing room Y (east wall). The centre arch is wider on both floors.
# Each record lists exterior X, Y, Z, width and height.
_HJERIM_BANKS = {
    0x81402: (
        (129600.325, 41141.537, -11227.867, 41.21, 70.97),
        (129666.063, 41141.537, -11227.693, 43.76, 70.70),
        (129729.005, 41141.529, -11227.709, 41.21, 70.73)),
    0x81406: (
        (130376.112, 41788.636, -11227.709, 41.21, 70.73),
        (130376.104, 41851.578, -11227.693, 43.76, 70.70),
        (130376.104, 41917.316, -11227.867, 41.21, 70.97)),
    0x8140A: (
        (130376.056, 41326.693, -11227.866, 41.21, 70.97),
        (130376.056, 41392.432, -11227.693, 43.76, 70.70),
        (130376.064, 41455.374, -11227.708, 41.21, 70.73)),
    0x8140C: (
        (130062.267, 41141.577, -11227.708, 41.21, 70.73),
        (130125.209, 41141.585, -11227.693, 43.76, 70.70),
        (130190.947, 41141.585, -11227.866, 41.21, 70.97)),
    0x81462: (
        (130488.711, 42043.028, -11519.694, 18.21, 33.79),
        (130488.710, 42072.079, -11519.612, 19.34, 33.67),
        (130488.714, 42099.893, -11519.619, 18.21, 33.68)),
    0x8146A: (
        (130488.714, 41147.479, -11519.619, 18.21, 33.68),
        (130488.710, 41175.294, -11519.612, 19.34, 33.67),
        (130488.710, 41204.344, -11519.694, 18.21, 33.79)),
    0x8146C: (
        (130313.297, 41028.931, -11519.694, 18.21, 33.79),
        (130342.347, 41028.931, -11519.612, 19.34, 33.67),
        (130370.162, 41028.927, -11519.619, 18.21, 33.68)),
    0x81470: (
        (129869.132, 40925.750, -11511.485, 18.21, 33.79),
        (129898.182, 40925.750, -11511.403, 19.34, 33.67),
        (129925.997, 40925.747, -11511.410, 18.21, 33.68)),
}


def _main_banks(rooms, street):
    """Replace the old chord fits in place and add three missing street views."""
    def key(row):
        return tuple(row[k] for k in ('cell', 'ref', 'x', 'y', 'z'))

    def numbers(names, coords):
        return {k: f'{v:.7f}' for k, v in zip(names.split(), coords, strict=True)}

    def target(row):
        return row['cell'] == '00016778' and int(row['ref'], 16) in _HJERIM_BANKS

    faces = [r for r in street if target(r)]
    by_room = {key(r): r for r in faces}
    if len(faces) != 21 or len(by_room) != 21 or any(
            r['shell'] != '0001ECFB' or r['world'] != '0001691D' or
            r['base'] != '000F3D0A' for r in faces):
        raise ValueError('Unexpected Hjerim street layout')
    for ref, bank in _HJERIM_BANKS.items():
        upper = ref < 0x81460
        south = ref in (0x81402, 0x8140C, 0x8146C, 0x81470)
        axis = 'x' if south else 'y'
        nx, ny = (0, -1) if south else (1, 0)
        panes = sorted((r for r in rooms if target(r) and int(r['ref'], 16) == ref),
                       key=lambda r: float(r[axis]))
        if len(panes) != 3 or any(
                r['base'] != ('00079036' if upper else '0007903A') or
                r['door'] != '000168DC' or r['linked'] != '00016970' or
                abs(float(r['nx']) - nx) > .001 or abs(float(r['ny']) - ny) > .001 or
                abs(float(r['w']) - 20.511) > .01 for r in panes):
            raise ValueError(f'Unexpected Hjerim interior wall {ref:08X}')
        # The original interior rectangles stop below the arch. Keep the
        # offset toward the room and centre the glass on the full opening.
        heights = (608.778, 608.876, 608.852) if upper else (371.031, 371.129, 371.105)
        scale = 1.60 if upper else .707
        for r, height, (x, y, z, width, span) in zip(panes, heights, bank, strict=True):
            face = by_room.get(key(r))
            if face is None:
                if r['status'] != 'outward':
                    raise ValueError(f'Missing Hjerim row {key(r)}')
                face = faces[0].copy()
                street.append(face)
            r.update(numbers('z w h X Y Z NX NY scale',
                             (height, 26.30, 45.60, x, y, z, nx, ny, scale)))
            r.update(status='candidate', material='clear')
            face.update({k: r[k] for k in ('cell', 'ref', 'x', 'y', 'z', 'X', 'Y', 'Z', 'NX', 'NY')})
            face.update(numbers('W H bias u0 u1', (width, span, .85, 0., 1.)))
            face.update(style='clear', status='candidate', reason='open')


def _key(row):
    return tuple(row[k] for k in ('cell', 'ref', 'x', 'y', 'z'))


def _set(row, names, values):
    row.update({k: f'{v:.7f}' for k, v in zip(names.split(), values, strict=True)})


def _bank(rooms, ref, axis, base, status):
    bank = sorted((r for r in rooms if r['cell'] == '00016778' and r['ref'] == ref),
                  key=lambda r: float(r[axis]))
    if len(bank) != 3 or any(
            r['base'] != base or r['door'] != '000168DC' or r['linked'] != '00016970'
            or r['status'] != status or abs(float(r['w']) - 20.511) > .01
            for r in bank):
        raise ValueError(f'Unexpected Hjerim wall {ref}')
    return bank


def _remaining_banks(rooms, street):
    # East bay and south end each have the same ascending sash order.
    banks = [('00081466', 'y', 1., 0.), ('00081474', 'x', 0., -1.)]
    faces = [f for f in street if f['cell'] == '00016778'
             and f['ref'] in ('00081466', '00081474')]
    by_key = {_key(f): f for f in faces}
    if len(faces) != 6 or len(by_key) != 6 or any(
            f['shell'] != '0001ECFB' or f['world'] != '0001691D' or
            f['base'] != '000F3D0A' or f['reason'] != 'open' for f in faces):
        raise ValueError('Unexpected Hjerim street map')
    # Interior height, full exterior glass width and height.
    dims = [(371.031, 18.21, 33.68), (371.129, 19.34, 33.67), (371.105, 18.21, 33.79)]
    for ref, axis, nx, ny in banks:
        bank = _bank(rooms, ref, axis, '0007903A', 'candidate')
        for r, (z, width, height) in zip(bank, dims, strict=True):
            f = by_key[_key(r)]
            # Room X/Y/Z already describe the true exterior centre, while
            # Exterior.tsv still has the shorter chord's lowered Z.
            _set(r, 'z w h NX NY scale', (z, 26.30, 45.60, nx, ny, .707))
            f.update({k: r[k] for k in ('z', 'X', 'Y', 'Z', 'NX', 'NY')})
            _set(f, 'W H bias', (width, height, .85))

    # The back walls are outward-only. Preserve the sash spacing,
    # move the projections above the stepped masonry and outside its face.
    # As on 8140B/81409 there are no corresponding cuts on the street.
    for ref, axis, normal, plane in (('000813FD', 'x', 'Y', 42346.),
                                     ('000813FE', 'y', 'X', 129170.)):
        if any(f['cell'] == '00016778' and f['ref'] == ref for f in street):
            raise ValueError(f'Unexpected street projection for {ref}')
        bank = _bank(rooms, ref, axis, '00079040', 'outward')
        for r, z, height in zip(bank, (627.105, 627.129, 627.031),
                                (-11227.867, -11227.849, -11227.923), strict=True):
            _set(r, 'z w h Z ' + normal, (z, 26.30, 45.60, height, plane))
            # The north eave runs across the last pane's upper corner.
            if ref == '000813FD':
                _set(r, 'X', (float(r['X']) - 14.,))


def update(rooms, street):
    _main_banks(rooms, street)
    _remaining_banks(rooms, street)
