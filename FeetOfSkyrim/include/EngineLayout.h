#pragma once

namespace FoS::layout
{
	inline constexpr std::uint64_t kCharacterInGraph = 0xC0;
	inline constexpr std::uint64_t kGraphDriver = 0x100;
	inline constexpr std::uint64_t kGraphSetup = 0x110;
	inline constexpr std::uint64_t kGraphHolder = 0x210;

	inline constexpr std::uint64_t kHolderFormType = 0x1A;
	inline constexpr std::uint8_t  kActorCharacterFormType = 62;

	inline constexpr std::uint64_t kSetupSkeleton = 0x20;
	inline constexpr std::uint64_t kSetupCharData = 0x40;
	inline constexpr std::uint64_t kCharDataDriverInfo = 0x88;

	inline constexpr std::uint64_t kInfoLegData = 0x10;
	inline constexpr std::uint64_t kInfoLegCount = 0x18;
	inline constexpr std::uint64_t kInfoLegCapacity = 0x1C;
	inline constexpr std::uint64_t kInfoScalarTail = 0x20;
	inline constexpr std::uint64_t kInfoScalarTailBytes = 0x28;
	inline constexpr std::uint64_t kInfoHeaderBytes = 0x50;

	// hkbFootIkDriverInfo scalar tail (verified against the 1.6.1170 driveToPose decompile)
	inline constexpr std::uint64_t kInfoRaycastUp = 0x20;
	inline constexpr std::uint64_t kInfoRaycastDown = 0x24;
	inline constexpr std::uint64_t kInfoOriginalGroundHeight = 0x28;
	inline constexpr std::uint64_t kInfoVerticalOffset = 0x2C;
	inline constexpr std::uint64_t kInfoCollisionFilter = 0x30;
	inline constexpr std::uint64_t kInfoForwardAlignFraction = 0x34;
	inline constexpr std::uint64_t kInfoSidewaysAlignFraction = 0x38;
	inline constexpr std::uint64_t kInfoSidewaysSampleWidth = 0x3C;
	inline constexpr std::uint64_t kInfoLockFeetWhenPlanted = 0x40;
	inline constexpr std::uint64_t kInfoUseCharacterUpVector = 0x41;
	inline constexpr std::uint64_t kInfoIsQuadrupedNarrow = 0x42;

	inline constexpr std::uint64_t kLegStride = 0x60;
	inline constexpr std::uint64_t kLegPrevAnkleRot = 0x00;
	inline constexpr std::uint64_t kLegKneeAxis = 0x10;
	inline constexpr std::uint64_t kLegToeTarget = 0x20;  // m_footEndLS
	inline constexpr std::uint64_t kLegPlantedHeight = 0x30;
	inline constexpr std::uint64_t kLegRaisedHeight = 0x34;
	inline constexpr std::uint64_t kLegMaxHeight = 0x38;
	inline constexpr std::uint64_t kLegMinHeight = 0x3C;
	inline constexpr std::uint64_t kLegMaxKneeDeg = 0x40;
	inline constexpr std::uint64_t kLegMinKneeDeg = 0x44;
	inline constexpr std::uint64_t kLegMaxAnkleDeg = 0x48;
	inline constexpr std::uint64_t kLegHipIndex = 0x4C;
	inline constexpr std::uint64_t kLegKneeIndex = 0x4E;
	inline constexpr std::uint64_t kLegAnkleIndex = 0x50;

	inline constexpr std::uint64_t kCharDataModelUp = 0x30;
	inline constexpr std::uint64_t kCharDataModelForward = 0x40;
	inline constexpr std::uint64_t kCharDataModelRight = 0x50;

	inline constexpr std::uint64_t kSkeletonRefPose = 0x38;
	inline constexpr std::uint64_t kSkeletonParentData = 0x18;
	inline constexpr std::uint64_t kSkeletonParentCount = 0x20;
	inline constexpr std::uint64_t kSkeletonBoneData = 0x28;
	inline constexpr std::uint64_t kSkeletonBoneCount = 0x30;
	inline constexpr std::uint64_t kBoneStride = 0x10;
	inline constexpr std::uint64_t kBoneNameMask = ~1ull;

	inline constexpr std::uint64_t kDriverDisabledFlag = 0x4A;

	inline constexpr std::uint64_t kOutputTrackCount = 0x04;
	inline constexpr std::uint64_t kOutputGainsSlot = 0xC4;
	inline constexpr int           kGainsTrackFloats = 12;

	inline constexpr std::uint64_t kRaceFlags = 0x108;
	inline constexpr std::uint32_t kRaceNoFootIkFlag = 0x200;

	inline constexpr REL::RelocationID kDriverSetDisabled{ 57855, 58428 };
	inline constexpr REL::RelocationID kStairPredicateCaller{ 42530, 43693 };
	inline constexpr REL::RelocationID kGaitPredicateCaller{ 39744, 40846 };
	inline constexpr REL::RelocationID kSceneModifierCaller{ 58795, 59458 };
	inline constexpr REL::RelocationID kPairedSyncCaller{ 62636, 63581 };
}
