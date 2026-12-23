// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ActorPolicy.h"

namespace Portal::ArrivalPolicy
{
	// A grid boundary in one world isn't a doorway. One side must be the
	// player's space and the other must still be the same attached scene.
	struct Side
	{
		ActorPolicy::Space space{};
		std::uint32_t generation{};
		bool operator==(const Side&) const = default;
	};
	constexpr bool Crossing(Side from, Side to, ActorPolicy::Space here)
	{
		return here && from.space && to.space && from.space != to.space &&
		       (from.space.room || to.space.room) &&
		       ((from.space == here && !from.generation && to.generation) ||
		        (to.space == here && !to.generation && from.generation));
	}

	// Tokens are compared only. Never retain or dereference engine navmesh
	// pointers. 0xffff alone is common during loading and isn't a stall.
	struct Cache
	{
		std::uintptr_t cell{}, mesh{};
		std::uint16_t triangle{ 0xffff };
		constexpr bool Valid() const { return cell && mesh && triangle != 0xffff; }
	};

	constexpr bool StillSource(Cache before, Cache current)
	{
		return before.Valid() && current.cell == before.cell &&
		       (current.mesh == before.mesh || !current.mesh);
	}

	// A shop can lock while Skyrim is still finding the street triangle.
	// This exception is only for an observed departure into the player's
	// world, never for someone still in a room that is going away.
	struct Departure
	{
		std::uint32_t landing{}, package{};
		std::uintptr_t body{};
		constexpr bool operator==(const Departure&) const = default;
		constexpr explicit operator bool() const { return landing && package && body; }
	};

	constexpr bool CanRetire(Side from, Side to, ActorPolicy::Space here, Departure route,
	    bool pathing, bool verified)
	{
		return from.space.room && here.world && to.space == here && Crossing(from, to, here) &&
		       route && pathing && verified;
	}

	constexpr bool Pending(Departure saved, Departure now, float seconds, bool replaced, bool pathing)
	{
		return saved && saved == now && !replaced && pathing && seconds >= 0.f && seconds <= 3.f;
	}

	// A companion can keep a temporary obstruction from the room after
	// crossing. A valid *street* triangle means the engine has caught up.
	struct Blocked
	{
		std::uint32_t task{}, interrupt{};
		std::uintptr_t body{};
		constexpr bool operator==(const Blocked&) const = default;
		constexpr explicit operator bool() const { return task && interrupt && body; }
	};

	// The follower was following the player outside when the shop locked.
	// Only a new obstruction seen during that lock can be released.
	struct DoorWait
	{
		Blocked route{};
		float still{}, age{};

		enum class Step { Drop, Watch, Resume };
		constexpr Step Observe(Blocked current, bool locked, bool pathing, bool moving, float elapsed)
		{
			age += elapsed;
			if (!(elapsed > 0.f && age <= 12.f) || !route.task || !route.body ||
			    route.task != current.task || route.body != current.body ||
			    (route.interrupt && current.interrupt != route.interrupt)) return Step::Drop;
			if (!locked) {
				const bool retry = route && !pathing && !moving && still >= 1.f;
				route = {};
				return retry ? Step::Resume : Step::Drop;
			}
			route = current;
			still = current && !pathing && !moving ? still + elapsed : 0.f;
			return Step::Watch;
		}
	};

	// A companion can step off the last indoor triangle immediately
	// before the transfer. An invalid triangle by itself proves nothing.
	constexpr bool LostAtExit(Cache known, Cache pending, Blocked previous, Blocked current, float age)
	{
		return known.Valid() && pending.triangle == 0xffff && pending.cell == known.cell &&
		       pending.mesh == known.mesh && previous.task && previous.task == current.task &&
		       previous.body && previous.body == current.body && age >= 0.f && age <= 1.f;
	}

	constexpr bool RetainedOrigin(Cache from, Cache now, bool lostAtExit)
	{
		return from.Valid() && now.cell == from.cell && now.mesh == from.mesh &&
		       now.triangle == (lostAtExit ? 0xffff : from.triangle);
	}

	// A nearby player is a normal follow stop, not a failed navigation
	// repair. Keep observing without spending a retry until they move.
	constexpr bool NeedsFollow(float distance)
	{
		return distance > 350.f && distance < 8192.f;
	}

	// A new obstruction outdoors may just be normal follow spacing. An
	// identical interruption carried through the door with the *room's*
	// path origin cannot be a normal street stop, even near the player.
	constexpr bool CheckBlockDistance(float distance, bool sameBlock)
	{
		return NeedsFollow(distance) || (sameBlock && distance >= 0.f && distance <= 350.f);
	}

	constexpr bool Stranded(Blocked initial, Blocked current, Cache from, Cache now,
	    float seconds, float moved, float distance, bool idle, bool lostAtExit = false, bool sameBlock = false, bool walkedOut = false)
	{
		return initial && current == initial && idle && seconds >= (sameBlock ? 1.f : 3.f) && seconds <= 24.f &&
		       moved >= 0.f && moved <= 128.f && CheckBlockDistance(distance, sameBlock && walkedOut) &&
		       RetainedOrigin(from, now, lostAtExit);
	}

	enum class Action { Wait, Stop, Refresh };
	constexpr Action Check(Cache before, Cache current, float seconds, float moved, bool ready)
	{
		if (!(seconds >= 0 && seconds <= 8.f) || !StillSource(before, current) ||
		    !(moved >= 0 && moved <= 24.f)) return Action::Stop;
		if (seconds < 0.6f || !ready || current.mesh != before.mesh || current.triangle != 0xffff) return Action::Wait;
		return Action::Refresh;
	}
}
