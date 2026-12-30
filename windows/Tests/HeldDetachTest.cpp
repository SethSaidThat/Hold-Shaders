// F3649. Desk test of HeldDetach.h, no game. The node below does what Skyrim 1.7.104 does: DetachChild (ID 70292) goes
// by the child's own index when it has one, whoever its parent is.
#include "Portal/HeldDetach.h"
#include <cstdio>
#include <vector>
static int failed = 0;
static void Check(bool ok, const char* what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++failed; }
struct Node
{
	Node*              parent = nullptr;
	unsigned           index = 0xFFFFFFFF;
	std::vector<Node*> children;
	void AttachChild(Node* a) { a->parent = this; a->index = static_cast<unsigned>(children.size()); children.push_back(a); }
	void DetachChild(Node* a)
	{
		if (a->index != 0xFFFFFFFF) {
			if (a->index >= children.size() || !children[a->index]) return;
			auto* gone = children[a->index];
			children[a->index] = nullptr;
			gone->parent = nullptr;
			gone->index = 0xFFFFFFFF;
			return;
		}
		for (auto*& c : children) if (c == a) { c = nullptr; a->parent = nullptr; }
	}
};
struct World
{
	Node game, ours, manager, sky, land, street[9];
	World()
	{
		game.AttachChild(&manager); game.AttachChild(&sky); game.AttachChild(&land);
		for (auto& s : street) ours.AttachChild(&s);
	}
	bool GameWhole() const { return manager.parent == &game && sky.parent == &game && land.parent == &game; }
};
int main()
{
	{
		World w;
		for (auto& s : w.street) w.game.DetachChild(&s);
		Check(!w.GameWhole() && w.manager.parent == nullptr, "without the guard the game loses its first child, the node manager (report 1361)");
	}
	{
		World w;
		bool  all = true;
		for (auto& s : w.street) { all = Portal::HeldDetach::OffItsRoot(&s, &w.game) && all; w.game.DetachChild(&s); }
		bool off = true;
		for (auto& s : w.street) off = off && !s.parent;
		Check(all && off, "with it all nine street cells come off our root");
		Check(w.GameWhole(), "and the game keeps every child of its own");
	}
	{
		World w;
		Node  own;
		w.game.AttachChild(&own);
		Check(!Portal::HeldDetach::OffItsRoot(&own, &w.game) && own.parent == &w.game, "a cell under the game's own root is left to the game");
		w.game.DetachChild(&own);
		Check(!own.parent && w.GameWhole(), "and the game takes off exactly that one");
		Check(!Portal::HeldDetach::OffItsRoot(&own, &w.game) && !Portal::HeldDetach::OffItsRoot(static_cast<Node*>(nullptr), &w.game), "a cell with no root or no 3D: nothing to do");
	}
	{
		// The bytes of ID 15955 + 0x35 in Skyrim 1.7.104: mov rcx,[rcx]; test; je; mov dl,1; call; mov rax,[rbx]
		std::uint8_t code[]{ 0x48, 0x8B, 0x09, 0x48, 0x85, 0xC9, 0x74, 0x15, 0xB2, 0x01, 0xE8, 0, 0, 0, 0, 0x48, 0x8B, 0x03 };
		const auto   base = reinterpret_cast<std::uintptr_t>(code);
		const auto   target = base + 0x1234;
		const auto   rel = static_cast<std::int32_t>(target - (base + 15));
		std::memcpy(code + 11, &rel, 4);
		Check(Portal::HeldDetach::FindCall(base, sizeof(code), target) == base + 10, "the call to the cell detach is found");
		Check(Portal::HeldDetach::FindCall(base, sizeof(code), target + 1) == 0, "another call isn't taken for it");
		Check(Portal::HeldDetach::FindCall(base, 14, target) == 0, "nothing is read past the end");
	}
	std::printf(failed ? "%d FAILED\n" : "all ok\n", failed);
	return failed != 0;
}
