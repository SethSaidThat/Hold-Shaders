#pragma once

// F3666: a loose item of a room that is shown behind glass or a door stays in that room.
//
// When a body moves, Skyrim (ID 19826) also looks which cell its item is in now. With the player outdoors
// (TES::interiorCell is null) it takes the player's worldspace, looks up the cell at the item's x and y (ID 13717) and,
// if that isn't the item's own cell, moves the item there (ID 19799). The game never has a room running while the player
// is outdoors, we do: a cup that settled in the Guard House at (-176, -567) was moved into Whiterun's cell (-1, -1) and
// was gone from its table, also after walking in. With the player indoors the game doesn't look at all.
// No game types in here: windows/Tests/RoomItemsTest.cpp runs it at the desk.

#include <algorithm>

namespace Portal::RoomItems
{
	// What the game is told when it asks for the cell at a moved thing's x and y: a room's thing is in its room.
	// a_moved: the thing, null if unknown. a_lookup: the game's own look.
	template <class Ref, class Lookup>
	auto CellOf(Ref* a_moved, Lookup&& a_lookup) -> decltype(a_lookup())
	{
		auto* own = a_moved ? a_moved->GetParentCell() : nullptr;
		return own && own->IsInteriorCell() ? own : a_lookup();
	}

	// The space the things of a room take up, to know one that was moved out: it kept its place in the room's own numbers.
	struct Space
	{
		float from[3]{}, to[3]{};
		bool  any = false;

		void Add(float a_x, float a_y, float a_z)
		{
			const float at[3]{ a_x, a_y, a_z };
			for (int i = 0; i < 3; ++i) {
				from[i] = any ? (std::min)(from[i], at[i]) : at[i];
				to[i] = any ? (std::max)(to[i], at[i]) : at[i];
			}
			any = true;
		}

		[[nodiscard]] bool Holds(float a_x, float a_y, float a_z) const
		{
			constexpr float margin = 64.0f;
			const float     at[3]{ a_x, a_y, a_z };
			for (int i = 0; i < 3; ++i) {
				if (!(at[i] >= from[i] - margin && at[i] <= to[i] + margin)) return false;
			}
			return any;
		}
	};

	// The number of the outdoor cell at a coordinate, as the game counts them.
	inline int Grid(float a_at)
	{
		const int cut = static_cast<int>(a_at);
		return (a_at - static_cast<float>(cut) < 0.0f ? cut - 1 : cut) >> 12;
	}
}
