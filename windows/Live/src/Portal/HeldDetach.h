#pragma once

// F3649: a cell we hold behind glass or a door hangs under our own root, not under the game's.
//
// Skyrim's cell detach (ID 19130 + 0x26F) takes the cell's 3D off TES::objRoot. NiNode::DetachChild (ID 70292) goes by
// the index the child carries and doesn't look whose child it is: with the 3D still under our root, the game took its
// own child with that number away instead, for the first cell the temporary node manager, and crashed the next time it
// used it (ID 13292). Off our root first, the 3D carries no index and the game's detach leaves its own children alone.
// No game types in here: windows/Tests/HeldDetachTest.cpp runs it at the desk.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace Portal::HeldDetach
{
	// a_node: the cell's 3D, which the caller keeps alive. True if it was under another root than the game's.
	template <class Node, class Root>
	bool OffItsRoot(Node* a_node, Root* a_gameRoot)
	{
		if (!a_node || !a_node->parent || a_node->parent == a_gameRoot) return false;
		a_node->parent->DetachChild(a_node);
		return true;
	}

	// Where in the first a_size bytes at a_code the call to a_target is (its 5 bytes, E8 and a displacement); 0: nowhere.
	// The spot in the grid's detach of one cell moves between builds of the game, the cell detach it calls doesn't change.
	inline std::uintptr_t FindCall(std::uintptr_t a_code, std::size_t a_size, std::uintptr_t a_target)
	{
		for (std::size_t i = 0; i + 5 <= a_size; ++i) {
			const auto* at = reinterpret_cast<const std::uint8_t*>(a_code + i);
			if (*at != 0xE8) continue;
			std::int32_t displacement = 0;
			std::memcpy(&displacement, at + 1, sizeof(displacement));
			if (a_code + i + 5 + static_cast<std::intptr_t>(displacement) == a_target) return a_code + i;
		}
		return 0;
	}
}
