#include "Synthesis.h"

#include "EngineLayout.h"
#include "Planting.h"
#include "Rig.h"
#include "Util.h"
#include "Vec.h"

#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace FoS::synth
{
	namespace
	{
		constexpr int kBoneCap = 512;

		bool IsFootBoneName(const std::string& a_lower)
		{
			return a_lower.find("foot") != std::string::npos || a_lower.find("hoof") != std::string::npos ||
			       a_lower.find("paw") != std::string::npos || a_lower.find("toe") != std::string::npos;
		}

		struct LegChain
		{
			int          hip;
			int          knee;
			int          ankle;
			RE::NiPoint3 kneeAxis;
			float        planted;
			float        span;
		};

		RE::NiAVObject* BoneNode(RE::NiAVObject* a_root, const std::vector<std::uint64_t>& a_namePtrs, int a_bone)
		{
			char buffer[rig::kBoneNameCap];
			rig::ReadBoneName(a_namePtrs[a_bone], buffer, sizeof(buffer));
			return a_root->GetObjectByName(RE::BSFixedString(buffer));
		}

		int PickKneeBone(RE::NiAVObject* a_root, const std::vector<std::uint64_t>& a_namePtrs,
			const std::vector<int>& a_mids, int a_foot)
		{
			// pick the joint nearest the middle of the chain by accumulated bone length;
			// local translations are pose-invariant, so mirrored legs always agree
			int best = a_mids[a_mids.size() / 2];

			auto* footNode = BoneNode(a_root, a_namePtrs, a_foot);
			if (!footNode) {
				return best;
			}
			std::vector<float> distFromFoot(a_mids.size(), 0.0f);
			float run = footNode->local.translate.Length();
			float total = run;
			for (std::size_t i = 0; i < a_mids.size(); ++i) {
				distFromFoot[i] = run;
				auto* node = BoneNode(a_root, a_namePtrs, a_mids[i]);
				if (!node) {
					return best;
				}
				const float segment = node->local.translate.Length();
				run += segment;
				total += segment;
			}
			const float half = total * 0.5f;
			float bestErr = -1.0f;
			for (std::size_t i = 0; i < a_mids.size(); ++i) {
				const float err = std::fabs(distFromFoot[i] - half);
				if (bestErr < 0.0f || err < bestErr) {
					bestErr = err;
					best = a_mids[i];
				}
			}
			return best;
		}

		bool AlreadyAttempted(const std::string& a_project)
		{
			static std::unordered_set<std::string> attempted;
			static std::mutex                      lock;
			std::scoped_lock                       guard(lock);
			return !attempted.insert(a_project).second;
		}
	}

	void BuildDriverInfo(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return;
		}
		auto* root = a_actor->Get3D();
		if (!root) {
			return;
		}
		auto graph = rig::ActiveGraph(a_actor);
		if (!graph) {
			return;
		}
		const std::string project = rig::ProjectName(graph.get());
		if (util::ToLower(project).find("firstperson") != std::string::npos) {
			return;
		}

		const rig::RigView view = rig::GetView(graph.get());
		if (view.access != rig::Access::kNoDriverInfo || !view.charData || !view.skeleton) {
			return;
		}

		if (AlreadyAttempted(project)) {
			return;
		}

		std::vector<std::uint64_t> namePtrs(kBoneCap);
		std::vector<std::int16_t>  parents(kBoneCap);
		const int boneCount = rig::ReadSkeleton(view.skeleton, namePtrs.data(), parents.data(), kBoneCap);
		if (boneCount < 3) {
			logger::info("[synth] {}: skeleton tables unreadable (rc={})", project, boneCount);
			return;
		}
		std::vector<std::string> lowered(boneCount);
		{
			char buffer[rig::kBoneNameCap];
			for (int i = 0; i < boneCount; ++i) {
				rig::ReadBoneName(namePtrs[i], buffer, sizeof(buffer));
				lowered[i] = util::ToLower(buffer);
			}
		}

		std::vector<int> feet;
		for (int i = 0; i < boneCount && static_cast<int>(feet.size()) < rig::kMaxLegs; ++i) {
			if (!IsFootBoneName(lowered[i])) {
				continue;
			}
			const int parent = parents[i];
			if (parent < 0 || IsFootBoneName(lowered[parent])) {
				continue;
			}
			feet.push_back(i);
		}

		const auto isAncestor = [&](int a_anc, int a_bone) {
			for (int c = parents[a_bone]; c >= 0; c = parents[c]) {
				if (c == a_anc) {
					return true;
				}
			}
			return false;
		};

		std::vector<LegChain> chains;
		for (const int foot : feet) {
			int junction = -1;
			for (int c = parents[foot]; c >= 0 && junction < 0; c = parents[c]) {
				for (const int other : feet) {
					if (other != foot && (other == c || isAncestor(c, other))) {
						junction = c;
						break;
					}
				}
			}

			int hip = -1;
			int knee = -1;
			if (junction >= 0) {
				int node = foot;
				while (parents[node] >= 0 && parents[node] != junction) {
					node = parents[node];
				}
				if (node != foot && parents[node] == junction) {
					hip = node;
					std::vector<int> mids;
					for (int c = parents[foot]; c >= 0 && c != hip; c = parents[c]) {
						mids.push_back(c);
					}
					if (mids.size() == 1) {
						knee = mids[0];
					} else if (!mids.empty()) {
						knee = PickKneeBone(root, namePtrs, mids, foot);
					}
				}
			}
			if (hip < 0 || knee < 0) {
				knee = parents[foot];
				hip  = (knee >= 0) ? parents[knee] : -1;
				if (knee < 0 || hip < 0) {
					continue;
				}
			}
			chains.push_back(LegChain{ hip, knee, foot, { 0.0f, 0.0f, 1.0f }, 0.0f, 0.0f });
		}
		if (chains.empty()) {
			logger::info("[synth] {}: no leg chains among {} bones", project, boneCount);
			return;
		}

		const float rootZ = root->world.translate.z;
		for (auto& chain : chains) {
			char ankleName[rig::kBoneNameCap], kneeName[rig::kBoneNameCap], hipName[rig::kBoneNameCap];
			rig::ReadBoneName(namePtrs[chain.ankle], ankleName, sizeof(ankleName));
			rig::ReadBoneName(namePtrs[chain.knee], kneeName, sizeof(kneeName));
			rig::ReadBoneName(namePtrs[chain.hip], hipName, sizeof(hipName));
			auto* ankleNode = root->GetObjectByName(RE::BSFixedString(ankleName));
			auto* kneeNode  = root->GetObjectByName(RE::BSFixedString(kneeName));
			auto* hipNode   = root->GetObjectByName(RE::BSFixedString(hipName));
			if (!ankleNode || !kneeNode || !hipNode) {
				logger::info("[synth] {}: missing 3D nodes for chain {}/{}/{}", project, hipName, kneeName, ankleName);
				return;
			}
			logger::info("[synth] {}: chain '{}' -> '{}' -> '{}'", project, hipName, kneeName, ankleName);
			const auto hipPos   = hipNode->world.translate;
			const auto kneePos  = kneeNode->world.translate;
			const auto anklePos = ankleNode->world.translate;
			chain.planted = anklePos.z - rootZ;
			chain.span    = (hipPos - anklePos).Length();

			const auto   thigh = kneePos - hipPos;
			const auto   shin  = anklePos - kneePos;
			RE::NiPoint3 axis  = vec::Cross(thigh, shin);
			const float  len   = axis.Length();
			if (len > 1e-3f) {
				// havok convention: positive rotation around the knee axis EXTENDS the limb,
				// the negative of the flex-positive thigh-cross-shin direction
				axis = axis * (-1.0f / len);
				chain.kneeAxis = vec::Unrotate(kneeNode->world.rotate, axis);
			} else {
				chain.kneeAxis = { 0.0f, 0.0f, 1.0f };
			}
		}

		const auto& donor = rig::Donor();

		float unitScale = 1.0f;
		if (donor.captured && donor.plantedHeight != 0.0f && std::fabs(donor.plantedHeight) < 2.0f) {
			unitScale = RE::bhkWorld::GetWorldScale();
		}

		const int         count = static_cast<int>(chains.size());
		const std::size_t bytes = layout::kInfoHeaderBytes + static_cast<std::size_t>(count) * layout::kLegStride;
		auto*             block = static_cast<std::uint8_t*>(RE::malloc(bytes));
		if (!block) {
			return;
		}
		std::memset(block, 0, bytes);
		static REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE_hkbFootIkDriverInfo[0] };
		*reinterpret_cast<std::uintptr_t*>(block) = vtable.address();
		*reinterpret_cast<std::uint32_t*>(block + 0x8) = 0x1ffff;
		*reinterpret_cast<std::uint64_t*>(block + layout::kInfoLegData) =
			reinterpret_cast<std::uint64_t>(block + layout::kInfoHeaderBytes);
		*reinterpret_cast<std::int32_t*>(block + layout::kInfoLegCount)     = count;
		*reinterpret_cast<std::uint32_t*>(block + layout::kInfoLegCapacity) = static_cast<std::uint32_t>(count) | 0x80000000u;
		if (donor.captured) {
			std::memcpy(block + layout::kInfoScalarTail, donor.scalarTail, layout::kInfoScalarTailBytes);
		} else {
			auto* tail = reinterpret_cast<float*>(block + layout::kInfoScalarTail);
			tail[0] = 0.5f;
			tail[1] = 0.8f;
			tail[2] = 0.0f;
			tail[3] = 0.0f;
		}

		for (int i = 0; i < count; ++i) {
			auto* leg = block + layout::kInfoHeaderBytes + static_cast<std::size_t>(i) * layout::kLegStride;
			auto* f   = reinterpret_cast<float*>(leg);
			f[3] = 1.0f;
			f[layout::kLegKneeAxis / 4 + 0] = chains[i].kneeAxis.x;
			f[layout::kLegKneeAxis / 4 + 1] = chains[i].kneeAxis.y;
			f[layout::kLegKneeAxis / 4 + 2] = chains[i].kneeAxis.z;
			const float planted = chains[i].planted * unitScale;
			const float span    = chains[i].span * unitScale;
			f[layout::kLegPlantedHeight / 4] = planted;
			f[layout::kLegRaisedHeight / 4]  = planted + 0.30f * span;
			f[layout::kLegMaxHeight / 4]     = planted + 0.45f * span;
			f[layout::kLegMinHeight / 4]     = planted - 0.30f * span;
			f[layout::kLegMaxKneeDeg / 4]    = donor.captured ? donor.maxKneeDeg : 170.0f;
			f[layout::kLegMinKneeDeg / 4]    = donor.captured ? donor.minKneeDeg : 10.0f;
			f[layout::kLegMaxAnkleDeg / 4]   = donor.captured ? donor.maxAnkleDeg : 60.0f;
			auto* indices = reinterpret_cast<std::int16_t*>(leg + layout::kLegHipIndex);
			indices[0] = static_cast<std::int16_t>(chains[i].hip);
			indices[1] = static_cast<std::int16_t>(chains[i].knee);
			indices[2] = static_cast<std::int16_t>(chains[i].ankle);
		}

		const int rc = rig::InstallDriverInfo(view.charData, reinterpret_cast<std::uint64_t>(block));
		if (rc == 1) {
			logger::info("[synth] {}: driver info built with {} leg(s), unitScale={:.4f}, donor={}",
				project, count, unitScale, donor.captured);
			for (int i = 0; i < count; ++i) {
				logger::info("[synth]   leg[{}] hip={} knee={} ankle={} planted={:.3f} span={:.3f} kneeAxis=({:.2f},{:.2f},{:.2f})",
					i, chains[i].hip, chains[i].knee, chains[i].ankle,
					chains[i].planted * unitScale, chains[i].span * unitScale,
					chains[i].kneeAxis.x, chains[i].kneeAxis.y, chains[i].kneeAxis.z);
			}
			planting::WakeDriver(a_actor);
		} else {
			RE::free(block);
			if (rc == -2) {
				logger::info("[synth] {}: fault while installing the block", project);
			}
		}
	}
}
