#pragma once

#include "Portal/ActorPolicy.h"
#include <RE/Skyrim.h>
#include <cmath>

namespace Portal::ActorScope
{
	inline ActorPolicy::Space SpaceOf(const RE::TESObjectCELL* a_cell)
	{
		if (!a_cell) {
			return {};
		}
		if (a_cell->IsInteriorCell()) {
			return { a_cell->GetFormID(), 0 };
		}
		auto* world = a_cell->GetRuntimeData().worldSpace;
		return { 0, world ? world->GetFormID() : 0 };
	}

	inline bool ValidPosition(const RE::NiPoint3& a_at)
	{
		// Reject coordinates outside a signed 32-bit cell range before
		// converting the XY position to a cell key or transforming a skeleton.
		constexpr float limit = 2147483648.f * 4096.f;
		return a_at.x >= -limit && a_at.x < limit && a_at.y >= -limit && a_at.y < limit && std::isfinite(a_at.z);
	}

	inline bool Eligible(RE::Actor* a_actor)
	{
		if (!a_actor || a_actor->IsPlayerRef() || a_actor->IsDeleted() || a_actor->IsDisabled() ||
		    !ValidPosition(a_actor->GetPosition())) {
			return false;
		}
		const auto* race = a_actor->GetRace();
		return race && !race->data.flags.any(RE::RACE_DATA::Flag::kFlies) && !a_actor->AsActorState()->IsFlying();
	}

	inline bool Belongs(RE::Actor* a_actor, const RE::TESObjectCELL* a_cell)
	{
		return a_cell && a_actor && a_actor->GetParentCell() == a_cell && a_cell->IsAttached() &&
		       SpaceOf(a_cell) && Eligible(a_actor);
	}

	inline bool Resident(RE::Actor* a_actor, const RE::TESObjectCELL* a_grid)
	{
		const auto* owner = a_actor ? a_actor->GetParentCell() : nullptr;
		if (!owner || !a_grid || a_grid->IsInteriorCell() || !a_grid->IsAttached() || !Eligible(a_actor)) {
			return false;
		}
		const auto* world = a_grid->GetRuntimeData().worldSpace;
		const auto* persistent = world ? world->persistentCell : nullptr;
		return ActorPolicy::Resident(owner->GetFormID(), a_grid->GetFormID(), persistent ? persistent->GetFormID() : 0,
			SpaceOf(owner).world, SpaceOf(a_grid).world);
	}
}
