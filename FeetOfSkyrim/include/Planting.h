#pragma once

#include "Options.h"

namespace FoS::planting
{
	void SeedActor(RE::Actor* a_actor);

	[[nodiscard]] bool ShouldSuppress(RE::Actor* a_actor, const OptionSet& a_opts);
	[[nodiscard]] bool WithinIkRange(RE::Actor* a_actor, float a_limit);

	void DriverTick(RE::Actor* a_actor, void* a_driver, bool a_wake);

	void SetSceneHold(RE::Actor* a_actor, bool a_hold);
	[[nodiscard]] bool IsHeld(RE::Actor* a_actor);
	void ClearSceneHolds();

	void HoldDriver(RE::Actor* a_actor, bool a_hold);

	inline void WakeDriver(RE::Actor* a_actor)
	{
		HoldDriver(a_actor, false);
	}

	void ReseedActor(RE::Actor* a_actor);
	void ReseedAll();
	void ClearAllSeeds();
}
