#pragma once

#include "Options.h"
#include "Rig.h"

#include <mutex>
#include <unordered_map>
#include <vector>

namespace FoS
{
	class LegIk : public REX::Singleton<LegIk>
	{
	public:
		void SolveOnPose(RE::Actor* a_actor, void* a_graph, void* a_driver, void* a_output, const OptionSet& a_opts);

	private:
		struct Leg
		{
			std::int16_t      hip = -1;
			std::int16_t      knee = -1;
			std::int16_t      ankle = -1;
			RE::BSFixedString ankleName;
			float             offset = 0.0f;
			float             pitch = 0.0f;
			float             toeOffset[3] = {};
			float             groundZ = 0.0f;
			float             pendingZ = 0.0f;
			int               pendingCount = 0;
			float             animPos[3] = {};
			float             animRot[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
			float             kneeAxisLocal[3] = {};
			float             plantedHeight = 0.0f;
			float             raisedHeight = 0.0f;
			float             minAnkleHeight = 0.0f;
			float             maxAnkleHeight = 0.0f;
			float             groundNormal[3] = { 0.0f, 0.0f, 1.0f };
			float             groundXY[2] = {};
			bool              hasGround = false;
			bool              hasKneeAxis = false;
			bool              animZFresh = false;
			bool              groundPrimed = false;
			bool              hasToe = false;
			bool              toeChecked = false;
			bool              primed = false;
		};

		struct DriverState
		{
			Leg                       legs[rig::kMaxLegs];
			int                       legCount = 0;
			std::vector<std::int16_t> parents;
			int                       boneCount = 0;
			float                     fwdAlignFraction = 0.0f;
			float                     sideAlignFraction = 0.0f;
			float                     alignQ[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
			float                     modelFwd[3] = { 0.0f, 1.0f, 0.0f };
			float                     modelRight[3] = { 1.0f, 0.0f, 0.0f };
			bool                      quadNarrow = false;
			bool                      ready = false;
			bool                      unusable = false;
			std::uint32_t             stamp = 0;
			std::uint32_t             lastProbe = 0;
			float                     pelvisDrop = 0.0f;
		};

		std::unordered_map<std::uint64_t, DriverState> _drivers;
		std::mutex                                     _lock;
		std::uint32_t                                  _pulse = 0;
	};
}
