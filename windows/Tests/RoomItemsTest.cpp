// F3666. Desk test of RoomItems.h, no game. Moved() below does what Skyrim 1.7.104 does after a body moved (ID 19826 +0x49C
// to +0x55D). The places are loose items of the Guard House and the grid cells Whiterun has in Skyrim.esm.
#include "Portal/RoomItems.h"
#include <cstdio>
#include <map>
#include <utility>
static int failed = 0;
static void Check(bool ok, const char* what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++failed; }
struct Cell { bool interior = false; bool IsInteriorCell() const { return interior; } };
struct Ref { Cell* cell = nullptr; float x = 0, y = 0; Cell* GetParentCell() { return cell; } };
static std::map<std::pair<int, int>, Cell> whiterun;
static Cell* Outdoors(float x, float y) { auto it = whiterun.find({ Portal::RoomItems::Grid(x), Portal::RoomItems::Grid(y) }); return it == whiterun.end() ? nullptr : &it->second; }
static void Moved(Ref& r, const Cell* playersRoom, bool guard)
{
	if (playersRoom) return;  // +4A3: only with the player outdoors
	auto  look = [&] { return Outdoors(r.x, r.y); };
	Cell* now = guard ? Portal::RoomItems::CellOf(&r, look) : look();
	if (now == r.cell || !now) return;
	r.cell = now;
}
int main()
{
	for (int x = -3; x <= 16; ++x) for (int y = -12; y <= 15; ++y) whiterun[{ x, y }];
	Cell room{ true };
	const float places[][2]{ { -176, -567 }, { 310, -820 }, { -540, 260 }, { 20, 15 } };
	int left = 0, kept = 0, inside = 0;
	for (auto& p : places) {
		Ref a{ &room, p[0], p[1] }, b = a, c = a;
		Moved(a, nullptr, false); left += a.cell != &room;
		Moved(b, nullptr, true); kept += b.cell == &room;
		Moved(c, &room, false); inside += c.cell == &room;
	}
	Check(left == 4, "without the guard every item that moves leaves its room while the player is outdoors (report 1374)");
	Check(inside == 4, "with the player in the room the game leaves them alone");
	Check(kept == 4, "with the guard they stay in their room");
	Ref cart{ &whiterun[{ 4, -2 }], 20600.0f, -7000.0f };
	Moved(cart, nullptr, true);
	Check(cart.cell == &whiterun[{ 5, -2 }], "an outdoor thing that rolls into the next cell still goes there");
	Check(Portal::RoomItems::CellOf(static_cast<Ref*>(nullptr), [] { return Outdoors(1, 1); }) == &whiterun[{ 0, 0 }], "nothing known about it: the game's own answer");
	Check(Portal::RoomItems::Grid(-176) == -1 && Portal::RoomItems::Grid(-4096) == -1 && Portal::RoomItems::Grid(-4097) == -2 && Portal::RoomItems::Grid(0) == 0 && Portal::RoomItems::Grid(4096) == 1, "grid numbers as the game counts them");
	Portal::RoomItems::Space s;
	Check(!s.Holds(0, 0, 0), "an empty room holds nothing");
	s.Add(-900, -1200, -50); s.Add(800, 700, 300);
	Check(s.Holds(-176, -567, 63) && !s.Holds(20600, -7000, -3640) && !s.Holds(-176, -567, -3640), "a moved item is known by its place in the room; one carried out into the street isn't taken back");
	return failed ? 1 : 0;
}
