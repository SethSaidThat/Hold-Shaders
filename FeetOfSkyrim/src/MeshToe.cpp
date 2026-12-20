#include "MeshToe.h"

#include "Vec.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <vector>

namespace FoS::mesh
{
	namespace
	{
		struct SkinWeights
		{
			std::uint16_t weight[4];
			std::uint8_t  bone[4];
		};
		static_assert(sizeof(SkinWeights) == 12);

		float DecodeHalf(std::uint16_t a_half)
		{
			const std::uint32_t sign = static_cast<std::uint32_t>(a_half & 0x8000u) << 16;
			const std::uint32_t exponent = (a_half >> 10) & 0x1Fu;
			const std::uint32_t mantissa = a_half & 0x3FFu;

			std::uint32_t bits;
			if (exponent == 0) {
				if (mantissa == 0) {
					bits = sign;
				} else {
					int           shift = 0;
					std::uint32_t m = mantissa;
					while (!(m & 0x400u)) {
						m <<= 1;
						++shift;
					}
					bits = sign | ((112u - shift) << 23) | ((m & 0x3FFu) << 13);
				}
			} else if (exponent == 31) {
				bits = sign | 0x7F800000u | (mantissa << 13);
			} else {
				bits = sign | ((exponent + 112u) << 23) | (mantissa << 13);
			}
			return std::bit_cast<float>(bits);
		}

		struct VertexReader
		{
			const std::uint8_t* packed = nullptr;
			std::uint32_t       stride = 0;
			std::uint32_t       weightsAt = 0;
			const std::uint8_t* livePositions = nullptr;
			std::uint32_t       count = 0;

			[[nodiscard]] RE::NiPoint3 Position(std::uint32_t a_index) const
			{
				if (livePositions) {
					return *reinterpret_cast<const RE::NiPoint3*>(livePositions + static_cast<std::size_t>(a_index) * 16);
				}
				return *reinterpret_cast<const RE::NiPoint3*>(packed + static_cast<std::size_t>(a_index) * stride);
			}

			[[nodiscard]] const SkinWeights& Weights(std::uint32_t a_index) const
			{
				return *reinterpret_cast<const SkinWeights*>(packed + static_cast<std::size_t>(a_index) * stride + weightsAt);
			}
		};

		bool OpenVertexReader(RE::BSGeometry* a_shape, RE::NiSkinPartition* a_partition, VertexReader& a_out)
		{
			if (!a_partition || a_partition->numPartitions == 0 || a_partition->vertexCount == 0) {
				return false;
			}
			auto& first = a_partition->partitions[0];
			if (!first.buffData || !first.buffData->rawVertexData) {
				return false;
			}

			auto       desc = first.vertexDesc;
			const auto flags = desc.GetFlags();
			if (!(flags & RE::BSGraphics::Vertex::VF_SKINNED)) {
				return false;
			}

			a_out.packed = first.buffData->rawVertexData;
			a_out.stride = desc.GetSize();
			a_out.weightsAt = desc.GetAttributeOffset(RE::BSGraphics::Vertex::VA_SKINNING);
			a_out.count = a_partition->vertexCount;
			if (a_out.stride == 0 || a_out.weightsAt + sizeof(SkinWeights) > a_out.stride) {
				return false;
			}

			if (auto* liveShape = a_shape->AsDynamicTriShape()) {
				a_out.livePositions = static_cast<const std::uint8_t*>(liveShape->GetDynamicTrishapeRuntimeData().dynamicData);
				if (!a_out.livePositions) {
					return false;
				}
			} else if (!(flags & RE::BSGraphics::Vertex::VF_VERTEX)) {
				return false;
			}
			return true;
		}

		void GatherSkinnedShapes(RE::NiAVObject* a_object, std::vector<RE::BSGeometry*>& a_out)
		{
			if (!a_object) {
				return;
			}
			if (auto* shape = a_object->AsGeometry()) {
				const auto& skin = shape->GetGeometryRuntimeData().skinInstance;
				if (skin && skin->skinData && skin->bones) {
					a_out.push_back(shape);
				}
				return;
			}
			if (auto* node = a_object->AsNode()) {
				for (const auto& child : node->GetChildren()) {
					GatherSkinnedShapes(child.get(), a_out);
				}
			}
		}

		bool InSubtree(RE::NiAVObject* a_bone, RE::NiAVObject* a_root)
		{
			for (auto* walk = a_bone; walk; walk = walk->parent) {
				if (walk == a_root) {
					return true;
				}
			}
			return false;
		}
	}

	bool FindToePoint(RE::NiAVObject* a_skeletonRoot, RE::NiAVObject* a_ankle, RE::NiPoint3& a_toeAnkleSpace)
	{
		if (!a_skeletonRoot || !a_ankle) {
			return false;
		}

		std::vector<RE::BSGeometry*> shapes;
		GatherSkinnedShapes(a_skeletonRoot, shapes);

		bool         any = false;
		float        farthestReach = -std::numeric_limits<float>::max();
		RE::NiPoint3 farthestBind;
		const RE::NiSkinData::BoneData* ankleBind = nullptr;

		std::vector<std::uint8_t> footBone;
		std::vector<RE::NiPoint3> soleVerts;

		for (auto* shape : shapes) {
			auto* skin = shape->GetGeometryRuntimeData().skinInstance.get();
			auto* skinData = skin->skinData.get();
			const std::uint32_t boneCount = skinData->bones;
			if (!skinData->boneData || boneCount == 0) {
				continue;
			}

			footBone.assign(boneCount, 0);
			std::int32_t ankleSlot = -1;
			bool         anyFootBone = false;
			for (std::uint32_t i = 0; i < boneCount; ++i) {
				auto* bone = skin->bones[i];
				if (!bone) {
					continue;
				}
				if (bone == a_ankle) {
					ankleSlot = static_cast<std::int32_t>(i);
				}
				if (InSubtree(bone, a_ankle)) {
					footBone[i] = 1;
					anyFootBone = true;
				}
			}
			if (ankleSlot < 0 || !anyFootBone) {
				continue;
			}

			VertexReader reader;
			if (!OpenVertexReader(shape, skin->skinPartition.get(), reader)) {
				continue;
			}

			soleVerts.clear();
			float lowest = std::numeric_limits<float>::max();
			float highest = -std::numeric_limits<float>::max();
			for (std::uint32_t v = 0; v < reader.count; ++v) {
				const auto& weights = reader.Weights(v);
				float       footShare = 0.0f;
				for (int k = 0; k < 4; ++k) {
					const auto b = weights.bone[k];
					if (b < boneCount && footBone[b]) {
						footShare += DecodeHalf(weights.weight[k]);
					}
				}
				if (footShare < 0.5f) {
					continue;
				}
				const auto p = reader.Position(v);
				soleVerts.push_back(p);
				lowest = std::min(lowest, p.z);
				highest = std::max(highest, p.z);
			}
			if (soleVerts.empty()) {
				continue;
			}

			const float  soleCeiling = lowest + std::max(0.25f * (highest - lowest), 0.5f);
			float        reach = -std::numeric_limits<float>::max();
			RE::NiPoint3 tip;
			bool         found = false;
			for (const auto& p : soleVerts) {
				if (p.z <= soleCeiling && p.y > reach) {
					reach = p.y;
					tip = p;
					found = true;
				}
			}
			if (!found) {
				for (const auto& p : soleVerts) {
					if (p.y > reach) {
						reach = p.y;
						tip = p;
						found = true;
					}
				}
			}

			if (found && reach > farthestReach) {
				farthestReach = reach;
				farthestBind = tip;
				ankleBind = &skinData->boneData[ankleSlot];
				any = true;
			}
		}

		if (!any || !ankleBind) {
			return false;
		}

		const auto& toBone = ankleBind->skinToBone;
		a_toeAnkleSpace = vec::Rotate(toBone.rotate, farthestBind) * toBone.scale + toBone.translate;
		return true;
	}
}
