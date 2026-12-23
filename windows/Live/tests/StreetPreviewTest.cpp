// SPDX-License-Identifier: GPL-3.0-or-later
#include "Portal/StreetPreview.h"

#include <cassert>
#include <initializer_list>

int main()
{
	using namespace Portal::StreetPreview;
	assert(HallFromStreet(0x165B5, 0x41248, 0x165D9, 0x1A26F, false, false));
	assert(HallFromStreet(0x165B5, 0x4816A, 0x75D6C, 0x1A26F, false, false));
	assert(!HallFromStreet(0x165B5, 0x41248, 0x165D9, 0x1A26F, true, false));
	assert(!HallFromStreet(0x165B5, 0x41248, 0x165D9, 0x1A26F, false, true));
	assert(!HallFromStreet(0x165B5, 0x165D9, 0x41248, 0x1A26F, false, false));
	assert(!HallFromStreet(0x165B5, 0x794E4, 0x77FA2, 0x1A26F, false, false));
	assert(!HallFromStreet(0x165B5, 0x41248, 0x165D9, 0x3C, false, false));
	assert(!HallFromStreet(0x165B3, 0x41248, 0x165D9, 0x1A26F, false, false));
	assert(HasPreview(0x040142F8, 0x040142F8));
	assert(!HasPreview(0x040142F8, 0));
	assert(!HasPreview(0x040142F8, 0x060142F8));
	assert(FortView(0x040142F8, 0x0401F3AB, 0x04017CFA, 0x04000800, 0x040142F8));
	assert(FortView(0x060142F8, 0x0601F3AB, 0x06017CFA, 0x06000800, 0x060142F8));
	assert(FortView(0x040142F8, 0x0401F34A, 0x04017C72, 0x04000800, 0x040142F8));
	assert(FortView(0x060142F8, 0x0601F34A, 0x06017C72, 0x06000800, 0x060142F8));
	assert(!FortView(0x040142F8, 0x0401F34A, 0x04017CFA, 0x04000800, 0x040142F8));
	assert(!FortView(0x040142F8, 0x0401F3AB, 0x04017C72, 0x04000800, 0x040142F8));
	assert(!FortView(0x040142F8, 0x04017C72, 0x0401F34A, 0x04000800, 0x040142F8));
	assert(!FortView(0x040142F8, 0x0401F34A, 0x06017C72, 0x04000800, 0x040142F8));
	assert(!FortView(0x040142F8, 0x04017CFA, 0x0401F3AB, 0x04000800, 0x040142F8));
	assert(!FortView(0x040142F8, 0x0401F3AB, 0x04017CFA, 0x3C, 0x040142F8));
	assert(!FortView(0x040142F8, 0x0401F3AB, 0x04017CFA, 0x04000800, 0x060142F8));
	assert(!FortView(0, 0x1F3AB, 0x17CFA, 0x800, 0));
	assert(Jail(0xEC551, 0x5E68C, 0x5D010));
	assert(!Jail(0xEC551, 0x5E68C, 0x5D011));
	assert(!Jail(0x173C4, 0x177B2, 0x5D010));
	assert(SeparateStreet(0x138CD, 0x173C4, 0x177B2, 0x3C, false, 2));
	assert(!SeparateStreet(0x138CD, 0x173C4, 0x177B2, 0x3C, true, 4));
	assert(!SeparateStreet(0x138CD, 0x173C4, 0x177B2, 0x3C, false, 1));
	assert(!SeparateStreet(0x138CD, 0x173C4, 0x177B3, 0x3C, false, 4));
	assert(!SeparateStreet(0x16784, 0x1680E, 0x16966, 0x1691D, false, 4));
	struct Pair {
		ID room, outside, street, door, link, target;
		float atEntrance;
	};
	constexpr Pair cases[] = {
		{ 0x161FF, 0xBCCB3, 0xBCCB4, 0x2D4A9, 0x2D4AA, 0x2D3E8, 345.f },
		{ 0x161FF, 0xBCCB3, 0xBCCB4, 0x2D4A7, 0x2D4AB, 0x2D3E7, 1228.f },
		{ 0x138CD, 0x173C4, 0x177B2, 0xEC551, 0x5E68C, 0x5D010, 1100.f },
		{ 0x138E1, 0x1735A, 0x177B8, 0x10CEEB, 0x10CF16, 0x10CEEA, 1100.f }
	};
	for (const auto& p : cases) {
		assert(Matches(p.room, p.outside, p.street, 0x3C));
		assert(!Matches(p.room, p.outside, p.street + 1, 0x3C));
		assert(!Matches(p.room, p.street, p.outside, 0x3C));
		assert(!Matches(p.room, p.outside, p.street, 0x16BB4));
		for (bool shown : {false, true}) {
			assert(Idle(p.room, p.door, p.link, p.target, p.atEntrance, false, shown));
			assert(!Idle(p.room, p.door, p.link, p.target, p.atEntrance, true, shown));
			assert(!Idle(p.room, p.door, p.link, p.target, 160.f, false, shown));
			assert(!Idle(p.room, p.door, p.link, p.target + 1, 500.f, false, shown));
			assert(!Idle(p.room, p.door, p.link + 1, p.target, 500.f, false, shown));
			assert(!Idle(p.room, p.outside, p.street, p.target, 500.f, false, shown));
		}
		assert(Idle(p.room, p.door, p.link, p.target, 240.f, false, false));
		assert(!Idle(p.room, p.door, p.link, p.target, 240.f, false, true));
	}
	assert(Matches(0x240B7, 0x240CA, 0x240BA, 0x3C));
	assert(!Matches(0x240B7, 0x240CA, 0x240BB, 0x3C));
	assert(!Matches(0x240B7, 0x240CA, 0x240BA, 0x16BB4));
	assert(!Idle(0x240B7, 0x240CA, 0x240BA, 0x3C, 750.f, false, false));
	assert(Entrance(0x16784) == 0x1680E);
	assert(Matches(0x16784, 0x1680E, 0x16966, 0x1691D));
	assert(!Matches(0x16784, 0x1680E, 0x16966, 0x3C));
	assert(!Matches(0x16784, 0x1680E, 0x16967, 0x1691D));
	assert(!Matches(0x16784, 0x16966, 0x1680E, 0x1691D));
	assert(!Matches(0x16785, 0x1680E, 0x16966, 0x1691D));
	assert(!Matches(0x240B7, 0x240CA, 0x240BA, 0x1691D));
	assert(!Idle(0x16784, 0x1680E, 0x16966, 0x1691D, 750.f, false, false));
	struct View { ID room, door, link, world; };
	constexpr View exits[]{
		{ 0x165B5, 0x165D9, 0x41248, 0x1A26F },
		{ 0x165B5, 0x75D7F, 0x1A702, 0x1A26F },
		{ 0x165B5, 0x75D6B, 0x4816B, 0x1A26F },
		{ 0x165B5, 0x75D6C, 0x4816A, 0x1A26F },
		{ 0x19454, 0x199D9, 0x37F3D, 0x37EDF },
		{ 0xCAB92, 0x109685, 0x107F03, 0x3C },
		{ 0xCAB92, 0x109686, 0x107F02, 0x3C },
		{ 0x1522F, 0x15A2D, 0x15E65, 0x3C },
		{ 0x6DAA0, 0x75A4B, 0x74069, 0x3C },
		{ 0x7C98B, 0x7C98F, 0x361EE, 0x3C },
		{ 0x7C98B, 0x7C98E, 0x36320, 0x3C },
		{ 0x7C98B, 0x7CB74, 0x36516, 0x3C },
	};
	for (const auto& e : exits) {
		assert(Entrance(e.room));
		assert(Matches(e.room, e.door, e.link, e.world));
		assert(!Matches(e.room, e.link, e.door, e.world));
		assert(!Matches(e.room, e.door, e.link + 1, e.world));
		assert(!Matches(e.room, e.door, e.link, e.world + 1));
		assert(!Matches(e.room + 1, e.door, e.link, e.world));
		assert(!Idle(e.room, e.door, e.link, e.world, 1000.f, false, false));
		assert(!SeparateStreet(e.room, e.door, e.link, e.world, false, 4));
		assert(HallView(e.room, e.door, e.link, e.world, false, false) == (e.room == 0x165B5));
		assert(!HallView(e.room, e.door, e.link, e.world, true, false));
		assert(!HallView(e.room, e.door, e.link, e.world, false, true));
	}
	assert(!Matches(0x165B5, 0x77FA2, 0x794E4, 0x1A26F));
	assert(!Matches(0x7C98B, 0x7C98F, 0x36320, 0x3C));
	assert(!Matches(0x7C98B, 0x7C98E, 0x36516, 0x3C));
	assert(!Matches(0x7C98B, 0x75A4B, 0x74069, 0x3C));
#ifndef WINDOWS_ONLY
	assert(TowerReturn(0x19454, 0x199D9, 0x37F3D, 0x37EDF, 0x199D9));
	assert(!TowerReturn(0x19454, 0x199D9, 0x37F3D, 0x37EDF, 0x75B5B));
	assert(!TowerReturn(0x19454, 0x75B5B, 0x75B5C, 0x37EDF, 0x75B5B));
	assert(!TowerReturn(0x19454, 0x199D9, 0x37F3D, 0x3C, 0x199D9));
	assert(!TowerReturn(0x1522F, 0x15A2D, 0x15E65, 0x3C, 0x15A2D));
#endif
	assert(!Matches(0x19454, 0x75B5B, 0x75B5C, 0x37EDF));
	assert(!Matches(0xCAB92, 0x109685, 0x107F02, 0x3C));
	assert(!Entrance(0x16BDC));
	assert(!Matches(0, 0, 0, 0x3C));
	assert(!Idle(0x165A3, 0x2D4A9, 0x2D4AA, 0x2D3E8, 500.f, false, false));
}
