"""Correct the exterior sightlines of the Emperor's Tower in the private desktop maps."""
from pathlib import Path
import argparse
import shutil

# The inside is larger than the castle shell. Preserve the relative spacing of
# the three southern windows on a single wall, at half scale. On the other
# sides use the outward face of the wall beyond the adjoining buttresses.
# Each key identifies the room's wall piece and the direction of its view.
LOCATIONS = {
    # On the courtyard side, clear the projecting fire cups and their supports.
    ("00073C5F", "N"): (-60599.02, 108360.),
    ("00073CC6", "N"): (-60023.02, 108360.),
    ("00075BFC", "N"): (-60311.02, 108360.),
    ("0003CE67", "W"): (-60571., 106566.),
    ("0003CE67", "E"): (-59478., 106792.51),
    ("00073C5F", "S"): (-61030., 106680.),
    ("00073CC5", "W"): (-60925.40, 107224.52),
    ("00073CC5", "E"): (-59460., 107080.52),
    ("00073CC6", "S"): (-60742., 106680.),
    ("00073CCA", "W"): (-60925.40, 107368.52),
    ("00074913", "W"): (-60925.40, 107296.52),
    ("00074913", "E"): (-59535., 107224.52),
    ("00075BFC", "S"): (-60886., 106680.),
}

def generate(source: Path, output: Path):
    if source.resolve() == output.resolve():
        raise ValueError("Use a separate output directory")
    original = (source / "Windows.tsv").read_text(encoding="utf-8-sig")
    lines = original.splitlines()
    fields = lines[0].split("\t")
    used = set()
    for n in range(1, len(lines)):
        parts = lines[n].split("\t")
        row = dict(zip(fields, parts, strict=True))
        if row["cell"] != "00019454" or row["status"] != "outward":
            continue
        if row["door"] != "000199D9" or row["linked"] != "00037F3D":
            raise ValueError("Review the castle entrance")
        orientation = (round(float(row["NX"])), round(float(row["NY"])))
        side = {(-1,0):"W", (1,0):"E", (0,-1):"S", (0,1):"N"}[orientation]
        key = row["ref"], side
        if key not in LOCATIONS:
            continue
        if key in used or abs(float(row["Z"]) + 7542.) > .1:
            raise ValueError(f"Unexpected tower geometry at {key}")
        used.add(key)
        for field, value in zip(("X", "Y"), LOCATIONS[key], strict=True):
            parts[fields.index(field)] = f"{value:.7f}"
        lines[n] = "\t".join(parts)
    if used != set(LOCATIONS):
        raise ValueError("Missing castle projections")
    output.mkdir(parents=True, exist_ok=True)
    (output / "Windows.tsv").write_bytes(("\n".join(lines)+"\n").encode())
    for name in ("Exterior.tsv", "Sun.tsv", "Shelter.tsv"):
        shutil.copyfile(source / name, output / name)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    opts = parser.parse_args()
    generate(opts.source, opts.output)

