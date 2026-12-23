#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace Portal::StreetReload
{
	// Only stable form IDs may cross the load boundary. In particular, a
	// persistent static can be assigned a different FFxxxxxx cell on load.
	struct Static
	{
		std::uint32_t ref, base, world;
		std::uint64_t tile;
		bool operator==(const Static&) const = default;
	};

	class Batch
	{
	public:
		void Clear()
		{
			pending.clear();
			remaining = 0;
		}

		void Remember(Static item)
		{
			const auto stable = [](auto id) { return id && id < 0xFF000000u; };
			if (stable(item.ref) && stable(item.base) && stable(item.world)) pending.push_back(item);
		}

		void Loaded(std::uint32_t world)
		{
			std::erase_if(pending, [=](const Static& item) { return item.world != world; });
			remaining = pending.empty() ? 0 : 60;
		}

		bool Active() const { return remaining != 0; }
		auto Size() const { return pending.size(); }

		// A runtime cell may only be attached several frames after the player.
		// Stop retrying immediately on a change of world or loss of identity.
		template <class Done>
		void Update(std::uint32_t world, Done done)
		{
			if (!Active()) return;
			std::erase_if(pending, [&](const Static& item) { return item.world != world || done(item); });
			if (!--remaining || pending.empty()) Clear();
		}

	private:
		std::vector<Static> pending;
		unsigned remaining{};
	};

	void FinishLoad(bool success);
	void Update();
}
