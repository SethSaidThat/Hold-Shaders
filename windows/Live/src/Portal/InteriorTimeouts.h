#pragma once

#include <cstdint>
#include <mutex>
#include <unordered_set>

namespace Portal
{
	// A timed-out interior can retain 3D after detach. Keep every entrance
	// to that cell on native travel until Skyrim tears down the loaded world.
	// Store IDs only, never a scene pointer or a setting in the player's INI.
	class InteriorTimeouts
	{
	public:
		bool Record(std::uint32_t cell, bool interior)
		{
			if (!cell || !interior) return false;
			std::scoped_lock guard(lock);
			return rooms.insert(cell).second;
		}

		bool Blocks(std::uint32_t destination, std::uint32_t source = 0) const
		{
			std::scoped_lock guard(lock);
			return !rooms.empty() && (rooms.contains(destination) || rooms.contains(source));
		}

		void ForgetWorld()
		{
			std::scoped_lock guard(lock);
			rooms.clear();
		}

	private:
		mutable std::mutex lock;
		std::unordered_set<std::uint32_t> rooms;
	};
}
