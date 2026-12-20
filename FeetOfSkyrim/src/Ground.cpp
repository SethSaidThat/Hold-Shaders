#include "Ground.h"

namespace FoS::ground
{
	namespace
	{
		constexpr float kRayUp = 40.0f;
		constexpr float kRayDown = 120.0f;
	}

	Probe Cast(RE::bhkWorld* a_world, const RE::NiPoint3& a_point, float a_up, float a_down,
		std::uint32_t a_filterGroup)
	{
		Probe       out;
		const float scale = RE::bhkWorld::GetWorldScale();
		const float fromZ = a_point.z + a_up;
		const float toZ   = a_point.z - a_down;

		RE::bhkPickData pick;
		pick.rayInput.from = RE::hkVector4(a_point.x * scale, a_point.y * scale, fromZ * scale, 0.0f);
		pick.rayInput.to   = RE::hkVector4(a_point.x * scale, a_point.y * scale, toZ * scale, 0.0f);
		const std::uint32_t group = a_filterGroup != 0 ?
		                                (a_filterGroup & 0xFFFF0000) :
		                                (RE::bhkCollisionFilter::GetSingleton()->GetNewSystemGroup() << 16);
		pick.rayInput.filterInfo.filter = group | static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);

		a_world->PickObject(pick);
		if (!pick.rayOutput.HasHit()) {
			return out;
		}
		out.hit = true;
		out.height = fromZ + (toZ - fromZ) * pick.rayOutput.hitFraction;
		const float nx = pick.rayOutput.normal.quad.m128_f32[0];
		const float ny = pick.rayOutput.normal.quad.m128_f32[1];
		const float nz = pick.rayOutput.normal.quad.m128_f32[2];
		const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
		if (len > 1e-4f) {
			out.normal = { nx / len, ny / len, nz / len };
			if (out.normal.z < 0.0f) {
				out.normal = { -out.normal.x, -out.normal.y, -out.normal.z };
			}
		}
		return out;
	}

	float HeightUnder(RE::bhkWorld* a_world, const RE::NiPoint3& a_point, bool& a_hit,
		std::uint32_t a_filterGroup)
	{
		const Probe probe = Cast(a_world, a_point, kRayUp, kRayDown, a_filterGroup);
		a_hit = probe.hit;
		return probe.hit ? probe.height : 0.0f;
	}
}
