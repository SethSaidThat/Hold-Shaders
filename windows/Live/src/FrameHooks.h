#pragma once

#include <atomic>

namespace FrameHooks
{
	// Skyrim can update the player while replacing the cells of a loaded game.
	inline std::atomic_bool loadingSave{ false };
	void Install();
	void BeginShutdown();
	void MarkArrivalFrame();
}
