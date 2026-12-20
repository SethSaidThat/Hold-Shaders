#pragma once

#include <string>

namespace FoS::rig
{
	inline constexpr int kMaxLegs = 8;
	inline constexpr int kBoneNameCap = 64;

	enum class Access : int
	{
		kFault = -2,
		kBadData = -1,
		kNull = 0,
		kOk = 1,
		kNoDriverInfo = 2,
	};

	struct LegSlot
	{
		float        toeTarget[3];  // m_footEndLS
		float        kneeAxis[3];
		float        plantedHeight;
		float        raisedHeight;
		float        maxAnkleHeight;
		float        minAnkleHeight;
		float        maxKneeDeg;
		float        minKneeDeg;
		float        maxAnkleDeg;
		std::int16_t hipIndex;
		std::int16_t kneeIndex;
		std::int16_t ankleIndex;
		char         hipBone[kBoneNameCap];
		char         kneeBone[kBoneNameCap];
		char         ankleBone[kBoneNameCap];
	};

	struct RigView
	{
		Access        access = Access::kNull;
		int           legCount = 0;
		std::uint64_t driver = 0;
		std::uint64_t driverInfo = 0;
		std::uint64_t charData = 0;
		std::uint64_t skeleton = 0;
		float         raycastUp = 0.0f;
		float         raycastDown = 0.0f;
		float         originalGroundHeight = 0.0f;
		float         verticalOffset = 0.0f;
		float         forwardAlignFraction = 0.0f;
		float         sidewaysAlignFraction = 0.0f;
		float         sidewaysSampleWidth = 0.0f;
		bool          lockFeetWhenPlanted = false;
		bool          isQuadrupedNarrow = false;
		LegSlot       legs[kMaxLegs] = {};
	};

	struct DonorInfo
	{
		std::uint8_t scalarTail[0x28] = {};
		float        plantedHeight = 0.0f;
		float        raisedHeight = 0.0f;
		float        maxHeight = 0.0f;
		float        minHeight = 0.0f;
		float        maxKneeDeg = 0.0f;
		float        minKneeDeg = 0.0f;
		float        maxAnkleDeg = 0.0f;
		bool         captured = false;
	};

	[[nodiscard]] RE::BSTSmartPointer<RE::BShkbAnimationGraph> ActiveGraph(RE::Actor* a_actor);
	[[nodiscard]] std::string ProjectName(const RE::BShkbAnimationGraph* a_graph);
	[[nodiscard]] RigView GetView(const RE::BShkbAnimationGraph* a_graph);

	int ReadRefPoseRot(std::uint64_t a_skeleton, int a_bone, float* a_outQuat);
	int ReadModelAxes(std::uint64_t a_charData, float* a_fwd, float* a_right);

	int SeedToeTarget(std::uint64_t a_driverInfo, int a_leg, const RE::NiPoint3& a_ankleSpace);
	int ClearToeTargets(std::uint64_t a_driverInfo);
	int ClampAnkleHeights(std::uint64_t a_driverInfo, int a_leg, float a_raise, float a_lower);
	int InstallDriverInfo(std::uint64_t a_charData, std::uint64_t a_block);
	int ReadSkeleton(std::uint64_t a_skeleton, std::uint64_t* a_namePtrs, std::int16_t* a_parents, int a_cap);
	int ReadBoneName(std::uint64_t a_namePtr, char* a_dst, int a_cap);

	[[nodiscard]] bool RaceAllowsFootIk(const RE::TESRace* a_race);
	[[nodiscard]] bool DriverSuspended(std::uint64_t a_driver);

	void CaptureDonor(std::uint64_t a_driverInfo);
	[[nodiscard]] const DonorInfo& Donor();

	void SuspendDriver(RE::Actor* a_actor, bool a_suspend);
	void RestartDriver(RE::Actor* a_actor);
}
