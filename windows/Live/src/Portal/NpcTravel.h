#pragma once

#include "Portal/PortalManager.h"

// NPCs using a door whose space behind it is shown: the portal's, or a room's merged beside it.
// The engine moves an NPC that takes a load door from where it stood in front of the door to the
// door's marker on the other side. With both sides alive and visible that is a jump you can watch. Here the NPC is put where it would be had it simply kept
// walking: its last position mapped through the door pair, like the player's crossing.
namespace Portal::NpcTravel
{
	// At kDataLoaded, with the portal hooks: NPCs walk through a door standing open without reaching
	// for it, and reaching for a shut one opens it (DoorUse).
	void Install();

	// Retain the player's actual exit for companions still in the room.
	void BeginExit(RE::FormID source, RE::FormID destination);

	// Finish any supported walk before the sleep/wait clock starts.
	void PrepareWait();
	// A retiring view still has both doors and their original cell generation.
	void Retire(const Manager::Active& a_portal);

	// A door pair and the cells of the space shown behind it.
	struct Doorway
	{
		Manager::Active                 pair;
		std::vector<RE::TESObjectCELL*> cells;
		bool                            passable{};
	};

	// Main thread, every frame a portal is active: the portal's doorway and those of the rooms
	// merged beside it.
	void Update(const std::vector<Doorway>& a_doorways, float a_delta);

	// A player crossing can interrupt an NPC between its mapped approach and
	// the native arrival marker. All other resets only cancel the animation.
	void Reset(const Manager::Active* a_crossing = nullptr);

	// A save about to be loaded, or the world torn down for the main menu: walks under way are
	// dropped, not finished (their coordinates are the old world's).
	void Forget();

	// Main thread, right before the world is drawn: actors passing the doorway stay opaque (the
	// engine fades them out and in around its transition, later in the frame than Update runs).
	void BeforeRender();

	// Only while the controlled street walk still owns the actor.
	bool StreetWalk(RE::Actor* actor, RE::NiPoint3& landing);

	// Main thread. Keep the selected entrance while a companion uses it.
	bool UsingEntrance(const Manager::Active& pair);
	// Only matching activations are deferred while the companion approaches.
	bool PendingApproach(RE::TESObjectREFR* actor, RE::TESObjectREFR* door);

	// The local pass owns an arriving actor throughout the handoff. Keep
	// its geometry in front of the door picture, including worn equipment.
	bool CrossingDoor(RE::FormID door);
	bool CrossingShape(const RE::BSGeometry* shape);
	bool IsArrivingShape(const RE::BSGeometry* a_shape);
	std::optional<std::array<float, 4>> PassagePlane(const Manager::Active& a_portal,
		RE::TESObjectREFR* a_door, const RE::NiPoint3& a_eye);

	// Main thread: the references of a_cell (just walked into, or loaded behind a door) are shown
	// at once for a_seconds, whatever fade-in the engine starts for them.
	void ShowAtOnce(RE::TESObjectCELL* a_cell, float a_seconds);

	// While an NPC is walked through a merged doorway it is drawn with the space it is seen in,
	// not the one its cell belongs to: on the porch with the world (the merged room is only shown
	// behind the door plane), behind the plane with the room. The 3D of the actors walked through
	// a_door that are, right now, the other way round than their cell says.
	void MergedOverrides(RE::FormID a_door, std::vector<RE::NiAVObject*>& a_withWorld, std::vector<RE::NiAVObject*>& a_withRoom);

	json Status();
}
