#pragma once

namespace FoS::ground
{
	struct Probe
	{
		float        height = 0.0f;
		RE::NiPoint3 normal{ 0.0f, 0.0f, 1.0f };
		bool         hit = false;
	};

	// a_filterGroup: the caster's own collision filter info (group bits exclude self-hits);
	// 0 falls back to a fresh system group, which does NOT exclude the caster's body.
	float HeightUnder(RE::bhkWorld* a_world, const RE::NiPoint3& a_point, bool& a_hit,
		std::uint32_t a_filterGroup = 0);

	// Ray from a_point + a_up*up down to a_point - a_down*up, in game units.
	Probe Cast(RE::bhkWorld* a_world, const RE::NiPoint3& a_point, float a_up, float a_down,
		std::uint32_t a_filterGroup = 0);
}
