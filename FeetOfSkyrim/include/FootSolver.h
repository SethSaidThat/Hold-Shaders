#pragma once

#include "Options.h"
#include "Rig.h"

#include <mutex>
#include <unordered_map>

namespace FoS
{
	class FootSolver : public REX::Singleton<FootSolver>
	{
	public:
		bool PreUpdate(RE::Actor* a_actor, void* a_driver, void* a_output, const OptionSet& a_opts);

	private:
		struct Channel
		{
			RE::BSFixedString ankleName[rig::kMaxLegs];
			float             groundZ[rig::kMaxLegs] = {};
			std::uint8_t      cushion[rig::kMaxLegs] = {};
			std::uint8_t      primedMask = 0;
			int               legCount = 0;
			bool              namesReady = false;
			std::uint32_t     stamp = 0;
		};

		std::unordered_map<std::uint64_t, Channel> _channels;
		std::mutex                                 _lock;
		std::uint32_t                              _pulse = 0;
		std::uint32_t                              _lastReport = 0;
	};
}
