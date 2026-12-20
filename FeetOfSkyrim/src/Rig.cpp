#include "Rig.h"

#include "EngineLayout.h"

#include <excpt.h>

namespace FoS::rig
{
	namespace
	{
		DonorInfo g_donor{};

		std::uint64_t At(std::uint64_t a_addr)
		{
			return *reinterpret_cast<std::uint64_t*>(a_addr);
		}

		RE::BSTSmartPointer<RE::BSAnimationGraphManager> GraphManager(RE::Actor* a_actor)
		{
			RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
			if (!a_actor->GetAnimationGraphManager(manager)) {
				return nullptr;
			}
			return manager;
		}

		RE::BSTSmartPointer<RE::BShkbAnimationGraph> GraphOf(RE::BSAnimationGraphManager* a_manager)
		{
			const std::uint32_t active = a_manager->GetRuntimeData().activeGraph;
			if (active >= a_manager->graphs.size()) {
				return nullptr;
			}
			return a_manager->graphs[active];
		}

		int ReadRig(std::uint64_t a_graph, RigView* a_out)
		{
			__try {
				a_out->driver = At(a_graph + layout::kGraphDriver);
				const std::uint64_t setup = At(a_graph + layout::kGraphSetup);
				if (!setup) {
					return static_cast<int>(Access::kNull);
				}
				const std::uint64_t charData = At(setup + layout::kSetupCharData);
				if (!charData) {
					return static_cast<int>(Access::kNull);
				}
				a_out->charData = charData;
				const std::uint64_t skeleton = At(setup + layout::kSetupSkeleton);
				if (!skeleton) {
					return static_cast<int>(Access::kNull);
				}
				a_out->skeleton = skeleton;
				const std::uint64_t info = At(charData + layout::kCharDataDriverInfo);
				if (!info) {
					return static_cast<int>(Access::kNoDriverInfo);
				}
				const int           count = *reinterpret_cast<std::int32_t*>(info + layout::kInfoLegCount);
				const std::uint64_t legs  = At(info + layout::kInfoLegData);
				if (count < 1 || count > kMaxLegs || !legs) {
					return static_cast<int>(Access::kBadData);
				}
				const std::uint64_t bones     = At(skeleton + layout::kSkeletonBoneData);
				const int           boneCount = *reinterpret_cast<std::int32_t*>(skeleton + layout::kSkeletonBoneCount);
				a_out->raycastUp             = *reinterpret_cast<const float*>(info + layout::kInfoRaycastUp);
				a_out->raycastDown           = *reinterpret_cast<const float*>(info + layout::kInfoRaycastDown);
				a_out->originalGroundHeight  = *reinterpret_cast<const float*>(info + layout::kInfoOriginalGroundHeight);
				a_out->verticalOffset        = *reinterpret_cast<const float*>(info + layout::kInfoVerticalOffset);
				a_out->forwardAlignFraction  = *reinterpret_cast<const float*>(info + layout::kInfoForwardAlignFraction);
				a_out->sidewaysAlignFraction = *reinterpret_cast<const float*>(info + layout::kInfoSidewaysAlignFraction);
				a_out->sidewaysSampleWidth   = *reinterpret_cast<const float*>(info + layout::kInfoSidewaysSampleWidth);
				a_out->lockFeetWhenPlanted   = *reinterpret_cast<const std::uint8_t*>(info + layout::kInfoLockFeetWhenPlanted) != 0;
				a_out->isQuadrupedNarrow     = *reinterpret_cast<const std::uint8_t*>(info + layout::kInfoIsQuadrupedNarrow) != 0;
				for (int i = 0; i < count; ++i) {
					const std::uint64_t leg = legs + static_cast<std::uint64_t>(i) * layout::kLegStride;
					const auto*         toe = reinterpret_cast<const float*>(leg + layout::kLegToeTarget);
					a_out->legs[i].toeTarget[0] = toe[0];
					a_out->legs[i].toeTarget[1] = toe[1];
					a_out->legs[i].toeTarget[2] = toe[2];
					const auto* axis = reinterpret_cast<const float*>(leg + layout::kLegKneeAxis);
					a_out->legs[i].kneeAxis[0] = axis[0];
					a_out->legs[i].kneeAxis[1] = axis[1];
					a_out->legs[i].kneeAxis[2] = axis[2];
					a_out->legs[i].plantedHeight  = *reinterpret_cast<const float*>(leg + layout::kLegPlantedHeight);
					a_out->legs[i].raisedHeight   = *reinterpret_cast<const float*>(leg + layout::kLegRaisedHeight);
					a_out->legs[i].maxAnkleHeight = *reinterpret_cast<const float*>(leg + layout::kLegMaxHeight);
					a_out->legs[i].minAnkleHeight = *reinterpret_cast<const float*>(leg + layout::kLegMinHeight);
					a_out->legs[i].maxKneeDeg     = *reinterpret_cast<const float*>(leg + layout::kLegMaxKneeDeg);
					a_out->legs[i].minKneeDeg     = *reinterpret_cast<const float*>(leg + layout::kLegMinKneeDeg);
					a_out->legs[i].maxAnkleDeg    = *reinterpret_cast<const float*>(leg + layout::kLegMaxAnkleDeg);
					a_out->legs[i].hipBone[0]   = '\0';
					a_out->legs[i].kneeBone[0]  = '\0';
					a_out->legs[i].ankleBone[0] = '\0';
					const int boneIndex[3] = {
						*reinterpret_cast<std::uint16_t*>(leg + layout::kLegHipIndex),
						*reinterpret_cast<std::uint16_t*>(leg + layout::kLegKneeIndex),
						*reinterpret_cast<std::uint16_t*>(leg + layout::kLegAnkleIndex),
					};
					a_out->legs[i].hipIndex   = static_cast<std::int16_t>(boneIndex[0]);
					a_out->legs[i].kneeIndex  = static_cast<std::int16_t>(boneIndex[1]);
					a_out->legs[i].ankleIndex = static_cast<std::int16_t>(boneIndex[2]);
					char* boneName[3] = {
						a_out->legs[i].hipBone,
						a_out->legs[i].kneeBone,
						a_out->legs[i].ankleBone,
					};
					for (int b = 0; b < 3; ++b) {
						if (bones && boneIndex[b] < boneCount) {
							const char* name = reinterpret_cast<const char*>(
								At(bones + static_cast<std::uint64_t>(boneIndex[b]) * layout::kBoneStride) & layout::kBoneNameMask);
							if (name) {
								int k = 0;
								for (; k < kBoneNameCap - 1 && name[k]; ++k) {
									boneName[b][k] = name[k];
								}
								boneName[b][k] = '\0';
							}
						}
					}
				}
				a_out->driverInfo = info;
				a_out->legCount   = count;
				return static_cast<int>(Access::kOk);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return static_cast<int>(Access::kFault);
			}
		}

		int CallSetDisabled(std::uintptr_t a_fn, std::uint64_t a_driver, bool a_disabled)
		{
			__try {
				reinterpret_cast<void (*)(std::uint64_t, bool)>(a_fn)(a_driver, a_disabled);
				return 1;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return -2;
			}
		}
	}

	RE::BSTSmartPointer<RE::BShkbAnimationGraph> ActiveGraph(RE::Actor* a_actor)
	{
		auto manager = GraphManager(a_actor);
		return manager ? GraphOf(manager.get()) : nullptr;
	}

	std::string ProjectName(const RE::BShkbAnimationGraph* a_graph)
	{
		return a_graph->projectName.empty() ? std::string{} : std::string(a_graph->projectName.c_str());
	}

	RigView GetView(const RE::BShkbAnimationGraph* a_graph)
	{
		RigView view{};
		view.access = static_cast<Access>(ReadRig(reinterpret_cast<std::uint64_t>(a_graph), &view));
		return view;
	}

	int ReadRefPoseRot(std::uint64_t a_skeleton, int a_bone, float* a_outQuat)
	{
		__try {
			const std::uint64_t refPose = At(a_skeleton + layout::kSkeletonRefPose);
			if (!refPose || a_bone < 0) {
				return 0;
			}
			const auto* q = reinterpret_cast<const float*>(
				refPose + static_cast<std::uint64_t>(a_bone) * 0x30 + 0x10);
			a_outQuat[0] = q[0];
			a_outQuat[1] = q[1];
			a_outQuat[2] = q[2];
			a_outQuat[3] = q[3];
			const float len2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
			return (len2 > 0.5f && len2 < 2.0f) ? 1 : 0;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return -2;
		}
	}

	int ReadModelAxes(std::uint64_t a_charData, float* a_fwd, float* a_right)
	{
		__try {
			if (!a_charData) {
				return 0;
			}
			const auto* fwd = reinterpret_cast<const float*>(a_charData + layout::kCharDataModelForward);
			const auto* right = reinterpret_cast<const float*>(a_charData + layout::kCharDataModelRight);
			for (int i = 0; i < 3; ++i) {
				a_fwd[i] = fwd[i];
				a_right[i] = right[i];
			}
			const float f2 = a_fwd[0] * a_fwd[0] + a_fwd[1] * a_fwd[1] + a_fwd[2] * a_fwd[2];
			const float r2 = a_right[0] * a_right[0] + a_right[1] * a_right[1] + a_right[2] * a_right[2];
			return (f2 > 0.5f && f2 < 2.0f && r2 > 0.5f && r2 < 2.0f) ? 1 : 0;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return -2;
		}
	}

	int SeedToeTarget(std::uint64_t a_driverInfo, int a_leg, const RE::NiPoint3& a_ankleSpace)
	{
		__try {
			const std::uint64_t legs = At(a_driverInfo + layout::kInfoLegData);
			if (!legs) {
				return 0;
			}
			auto* toe = reinterpret_cast<float*>(legs + static_cast<std::uint64_t>(a_leg) * layout::kLegStride + layout::kLegToeTarget);
			if (toe[0] * toe[0] + toe[1] * toe[1] + toe[2] * toe[2] > 1.0f) {
				return 0;
			}
			toe[0] = a_ankleSpace.x;
			toe[1] = a_ankleSpace.y;
			toe[2] = a_ankleSpace.z;
			toe[3] = 0.0f;
			return 1;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return -2;
		}
	}

	int ClearToeTargets(std::uint64_t a_driverInfo)
	{
		__try {
			if (!a_driverInfo) {
				return 0;
			}
			const int           count = *reinterpret_cast<std::int32_t*>(a_driverInfo + layout::kInfoLegCount);
			const std::uint64_t legs  = At(a_driverInfo + layout::kInfoLegData);
			if (count < 1 || count > kMaxLegs || !legs) {
				return -1;
			}
			for (int i = 0; i < count; ++i) {
				auto* toe = reinterpret_cast<float*>(legs + static_cast<std::uint64_t>(i) * layout::kLegStride + layout::kLegToeTarget);
				toe[0] = toe[1] = toe[2] = toe[3] = 0.0f;
			}
			return count;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return -2;
		}
	}

	int ClampAnkleHeights(std::uint64_t a_driverInfo, int a_leg, float a_raise, float a_lower)
	{
		__try {
			const std::uint64_t legs = At(a_driverInfo + layout::kInfoLegData);
			if (!legs) {
				return 0;
			}
			auto*       leg     = reinterpret_cast<float*>(legs + static_cast<std::uint64_t>(a_leg) * layout::kLegStride);
			const float planted = leg[layout::kLegPlantedHeight / 4];
			leg[layout::kLegMaxHeight / 4] = planted + a_raise;
			leg[layout::kLegMinHeight / 4] = planted - a_lower;
			return 1;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return -2;
		}
	}

	int InstallDriverInfo(std::uint64_t a_charData, std::uint64_t a_block)
	{
		__try {
			if (*reinterpret_cast<std::uint64_t*>(a_charData + layout::kCharDataDriverInfo)) {
				return 0;
			}
			*reinterpret_cast<std::uint64_t*>(a_charData + layout::kCharDataDriverInfo) = a_block;
			return 1;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return -2;
		}
	}

	int ReadSkeleton(std::uint64_t a_skeleton, std::uint64_t* a_namePtrs, std::int16_t* a_parents, int a_cap)
	{
		__try {
			const std::uint64_t parents   = At(a_skeleton + layout::kSkeletonParentData);
			const int           pCount    = *reinterpret_cast<std::int32_t*>(a_skeleton + layout::kSkeletonParentCount);
			const std::uint64_t bones     = At(a_skeleton + layout::kSkeletonBoneData);
			const int           boneCount = *reinterpret_cast<std::int32_t*>(a_skeleton + layout::kSkeletonBoneCount);
			if (!parents || !bones || boneCount < 1 || boneCount != pCount) {
				return 0;
			}
			const int n = boneCount < a_cap ? boneCount : a_cap;
			for (int i = 0; i < n; ++i) {
				a_namePtrs[i] = At(bones + static_cast<std::uint64_t>(i) * layout::kBoneStride) & layout::kBoneNameMask;
				a_parents[i]  = *reinterpret_cast<std::int16_t*>(parents + static_cast<std::uint64_t>(i) * 2);
			}
			return n;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return -2;
		}
	}

	int ReadBoneName(std::uint64_t a_namePtr, char* a_dst, int a_cap)
	{
		__try {
			if (!a_namePtr) {
				a_dst[0] = '\0';
				return 0;
			}
			const char* s = reinterpret_cast<const char*>(a_namePtr);
			int         k = 0;
			for (; k < a_cap - 1 && s[k]; ++k) {
				a_dst[k] = s[k];
			}
			a_dst[k] = '\0';
			return k;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			a_dst[0] = '\0';
			return -2;
		}
	}

	bool RaceAllowsFootIk(const RE::TESRace* a_race)
	{
		__try {
			const std::uint32_t flags = *reinterpret_cast<const std::uint32_t*>(
				reinterpret_cast<std::uint64_t>(a_race) + layout::kRaceFlags);
			return (flags & layout::kRaceNoFootIkFlag) == 0;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	bool DriverSuspended(std::uint64_t a_driver)
	{
		__try {
			return *reinterpret_cast<const std::uint8_t*>(a_driver + layout::kDriverDisabledFlag) != 0;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	void CaptureDonor(std::uint64_t a_driverInfo)
	{
		if (g_donor.captured) {
			return;
		}
		__try {
			const std::uint64_t legs = At(a_driverInfo + layout::kInfoLegData);
			if (!legs) {
				return;
			}
			const auto* tail = reinterpret_cast<const std::uint8_t*>(a_driverInfo + layout::kInfoScalarTail);
			for (std::uint64_t i = 0; i < layout::kInfoScalarTailBytes; ++i) {
				g_donor.scalarTail[i] = tail[i];
			}
			const auto* leg = reinterpret_cast<const float*>(legs);
			g_donor.plantedHeight = leg[layout::kLegPlantedHeight / 4];
			g_donor.raisedHeight  = leg[layout::kLegRaisedHeight / 4];
			g_donor.maxHeight     = leg[layout::kLegMaxHeight / 4];
			g_donor.minHeight     = leg[layout::kLegMinHeight / 4];
			g_donor.maxKneeDeg    = leg[layout::kLegMaxKneeDeg / 4];
			g_donor.minKneeDeg    = leg[layout::kLegMinKneeDeg / 4];
			g_donor.maxAnkleDeg   = leg[layout::kLegMaxAnkleDeg / 4];
			g_donor.captured      = true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
		}
	}

	const DonorInfo& Donor()
	{
		return g_donor;
	}

	void SuspendDriver(RE::Actor* a_actor, bool a_suspend)
	{
		if (!a_actor || !a_actor->GetCharController()) {
			return;
		}
		auto* cell = a_actor->GetParentCell();
		if (!cell || !cell->GetbhkWorld()) {
			return;
		}
		auto manager = GraphManager(a_actor);
		if (!manager) {
			return;
		}
		auto graph = GraphOf(manager.get());
		if (!graph) {
			return;
		}
		const RigView view = GetView(graph.get());
		if (!view.driver) {
			return;
		}
		static REL::Relocation<std::uintptr_t> setDisabled{ layout::kDriverSetDisabled };
		RE::BSSpinLockGuard                    guard(manager->GetRuntimeData().updateLock);
		if (CallSetDisabled(setDisabled.address(), view.driver, a_suspend) == -2) {
			logger::info("[rig] setDisabled({}) faulted (driver={:#x})", a_suspend, view.driver);
		}
	}

	void RestartDriver(RE::Actor* a_actor)
	{
		SuspendDriver(a_actor, true);
		SuspendDriver(a_actor, false);
	}
}
