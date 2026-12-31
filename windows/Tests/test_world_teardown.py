# SPDX-License-Identifier: GPL-3.0-or-later
"""F3708, F3714. Desk test, no game: every way out of the world unloads the street cells we attached.

Skyrim drops all attached scripts when the world is torn down (1.7.104: Main::ResetGame, ID 36601
+ 0x315 -> 35585 -> 35648 -> 35650 -> 54019 -> 54040 + 0x764 -> 104834) and binds again only the
references of its first data load (53560). A temporary reference in a cell that stays loaded has no
script from then on, until its cell is read from the plugins again.

usage: test_world_teardown.py [folder of the sources, default ../Live/src]"""
import pathlib, re, sys

src = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(__file__).parent.parent / "Live" / "src"
text = {n: re.sub(r"//[^\n]*", "", (src / n).read_text(encoding="utf-8")) for n in ("main.cpp", "Portal/PortalManager.cpp")}
ways = {}
for name, body in text.items():
    for m in re.finditer(r'LetGoOfWorld\("([^"]+)"\)', body):
        rest = body[m.end():m.end() + 700]
        rest = re.split(r"\bbreak;|\boriginal\(|\bfunc\(", rest)[0]
        ways[m.group(1)] = "RemoteCell::UnloadDetachedExteriors()" in rest


def next_game(unloads):
    """Whiterun's market shown behind the Bannered Mare's window, then this way out, then a new game."""
    first_load = {"PlayerRef"}                                   # bound again by the game
    street = {"glow switch 000B11EC", "scene trigger 000CC854"}  # temporary, read with their cell
    scripts = first_load | street
    loaded = set() if unloads else set(street)
    scripts = {r for r in scripts if r in first_load}            # DropAllRunningData, then 53560
    scripts |= street - loaded                                   # a cell read anew binds its references
    return street <= scripts


bad = 0
for way, unloads in ways.items():
    ok = next_game(unloads)
    bad += not ok
    print("ok  " if ok else "FAIL", f'"{way}":', "street objects have their scripts in the next game" if ok else "street objects have NO script in the next game")
if len(ways) != 3:
    bad += 1
    print("FAIL three ways out were expected, found", sorted(ways))
print("ALL PASS" if not bad else f"{bad} FAILED")
sys.exit(bool(bad))
