#pragma once

#include <array>

namespace FoS
{
	inline constexpr int kGainCount = 12;

	struct GainSpec
	{
		const char* gameSetting;
		const char* jsonKey;
		float       defaultValue;
		float       dragStep;
		float       dragMax;
	};

	inline constexpr std::array<GainSpec, kGainCount> kGainTable{ {
		{ "fIKOnOffGain", "onOff", 0.1f, 0.005f, 2.0f },
		{ "fIKGroundAscendingGain", "groundAscending", 0.1f, 0.005f, 2.0f },
		{ "fIKGroundDescendingGain", "groundDescending", 0.2f, 0.005f, 2.0f },
		{ "fIKFootPlantedGain", "footPlanted", 0.2f, 0.005f, 2.0f },
		{ "fIKFootRaisedGain", "footRaised", 0.1f, 0.005f, 2.0f },
		{ "fIKFootUnlockGain", "footUnlock", 0.2f, 0.005f, 2.0f },
		{ "fIKWorldFromModelFeedbackGain", "worldFromModelFeedback", 0.02f, 0.002f, 1.0f },
		{ "fIKErrorUpDownBias", "errorUpDownBias", 0.5f, 0.005f, 1.0f },
		{ "fIKAlignWorldFromModelGain", "alignWorldFromModel", 0.05f, 0.002f, 1.0f },
		{ "fIKHipOrientationGain", "hipOrientation", 0.8f, 0.005f, 2.0f },
		{ "fIKMaxKneeAngleDifference", "maxKneeAngleDifference", 1.5f, 0.01f, 3.14f },
		{ "fIKAnkleOrientationGain", "ankleOrientation", 0.5f, 0.005f, 2.0f },
	} };

	struct OptionSet
	{
		bool  enabled = true;
		bool  forceEnableOnStairs = true;
		bool  forceEnableWhileMoving = true;
		float maxIkDistance = 0.0f;
		bool  ostimIntegration = true;
		bool  debugLogging = false;

		bool  seedingEnabled = true;
		bool  dynamicSeeding = true;
		float toeReachScale = 0.85f;
		bool  applyToPlayer = true;
		bool  applyToNpcs = true;

		bool suppressWhileSwimming = true;
		bool suppressWhileSitting = true;
		bool suppressWhileMounted = true;
		bool suppressInKillmove = true;
		bool suppressWhenRagdolled = true;

		bool  adaptiveGains = false;
		float steepInclineDegrees = 35.0f;
		float steepAscendMult = 1.5f;
		float steepDescendMult = 1.5f;
		float steepPlantedMult = 1.25f;

		bool  clampAnkleHeight = false;
		float maxAnkleRaise = 25.0f;
		float maxAnkleLower = 20.0f;

		bool  edgeCushion = true;
		float cushionFrames = 12.0f;
		float edgeThreshold = 3.0f;

		bool synthesizeFootIk = false;
		bool customSolver = true;

		float solverLowerMs = 80.0f;
		float solverRaiseMs = 160.0f;
		float solverBodyMs = 350.0f;
		float solverEdgeFrames = 4.0f;
		float solverStepNoise = 2.0f;

		bool applyGainsToGameSettings = false;

		std::array<float, kGainCount> gains = [] {
			std::array<float, kGainCount> g{};
			for (int i = 0; i < kGainCount; ++i) {
				g[i] = kGainTable[i].defaultValue;
			}
			return g;
		}();
	};

	class Options : public REX::Singleton<Options>
	{
	public:
		void Load();
		void Save();
		void ApplyGainsToGameSettings() const;

		[[nodiscard]] OptionSet&       Get() { return _current; }
		[[nodiscard]] const OptionSet& Get() const { return _current; }
		[[nodiscard]] const OptionSet& Defaults() const { return _defaults; }

	private:
		OptionSet       _current;
		const OptionSet _defaults;
	};
}
