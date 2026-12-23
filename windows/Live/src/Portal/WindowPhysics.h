#pragma once

#include <cstdint>
#include <utility>

namespace Portal
{
	// In both editions, the remote street or room can only
	// advance after a player update has refreshed that view in this cell.
	// The frame hook can continue to run during barter and native loading.
	struct WindowFrame
	{
		std::uint32_t cell{};

		constexpr void Begin() { cell = 0; }
		constexpr void Ready(std::uint32_t current, float delta) { cell = delta > 0.f ? current : 0; }
		constexpr bool Consume(std::uint32_t current, bool paused, bool travelling)
		{
			return std::exchange(cell, 0u) == current && current && !paused && !travelling;
		}
	};

	// Written on the player update and consumed once on the main thread
	// after that frame's jobs. Never accessed from the Havok worker.
	inline WindowFrame windowFrame;
}
