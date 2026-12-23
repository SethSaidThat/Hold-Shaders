# Belethor's upper windows

The two painted side windows use the measured glass in WRHouseStores01.
The four porch transoms each retain three separate exterior openings.

Run the final survey step from the source root with Python 3.10 or later,
NumPy, lz4, embreex and PyNifly. Use a stock Skyrim Special Edition Data
directory containing Skyrim.esm and the original mesh archives.

    python -B Tools/BelethorUpper.py --data "<game>/Data" --tables Generated --out "work/Belethor" --pynifly "<directory containing pyn>"

If embreex is outside the Python search path, add --embreex with the
directory containing its package. The input can be the preceding base
tables or the corrected ones in this archive. Use a separate output
folder. The tool checks all twelve porch lights, pairs the side windows
with their gables and recalculates their shelter and sunlight.

Compare Windows.tsv, Exterior.tsv, Shelter.tsv and Sun.tsv in the output
with the four files directly under Generated. Running the survey on
this archive should reproduce those files. When applying the correction
to the preceding tables, use the four output files together in Generated.
Keep Generated/Expansions, patch tables and the VR survey separate.
StageLive.py combines the base and expansion tables during packaging.
