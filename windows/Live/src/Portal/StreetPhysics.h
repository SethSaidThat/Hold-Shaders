#pragma once

#include <RE/Skyrim.h>

namespace Portal::StreetPhysics
{
	static_assert(offsetof(RE::bhkWorld, toggleCollision) == 0xC5F9);
	// In 1.7.99 the game inserted 0x108 bytes before the physics settings.
	// The expanded layout has no named enable flag in CommonLib. Address
	// it from the world base, independent of the alignment of bhkWorldCinfo.
	inline constexpr std::ptrdiff_t extendedFlag = offsetof(RE::bhkWorld, toggleCollision) + 0x108;
	static_assert(extendedFlag == 0xC701);

	inline bool Expanded()
	{
		return REL::Module::IsAE() && REL::Module::get().version() >= SKSE::RUNTIME_SSE_1_7_99;
	}

	inline bool Active(const RE::bhkWorld& world)
	{
		if (Expanded()) {
			return reinterpret_cast<const std::uint8_t*>(&world)[extendedFlag] != 0;
		}
		return world.toggleCollision;
	}

	inline void Restore(RE::bhkWorld& world)
	{
		static REL::Relocation<std::uint8_t*> collisionOff{ REL::RelocationID(514184, 400334) };
		const bool enabled = *collisionOff == 0;
		if (Expanded()) {
			reinterpret_cast<std::uint8_t*>(&world)[extendedFlag] = enabled;
		} else {
			world.toggleCollision = enabled;
		}
	}
}
