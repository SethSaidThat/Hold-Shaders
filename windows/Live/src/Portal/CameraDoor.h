#pragma once

#include <algorithm>
#include <cmath>

namespace Portal::CameraDoor
{
	// A loaded room can have a shut door. Only a player already walking
	// on the room's copied collision still needs its camera cast then.
	constexpr bool Active(bool open, bool walkingInside)
	{
		return open || walkingInside;
	}

	// Door-relative coordinates, with positive depth behind the opening.
	// Keep the lateral coordinate signed until the ray meets the doorway.
	struct Point
	{
		float depth, side, height;
	};

	template <class V>
	Point Project(const V& at, const V& center, const V& inward)
	{
		const auto v = at - center;
		return { v.x * inward.x + v.y * inward.y, v.x * inward.y - v.y * inward.x, v.z };
	}

	inline Point Entry(Point from, Point to)
	{
		const float t = std::clamp(-from.depth / (to.depth - from.depth), 0.f, 1.f);
		return { 0.f, std::lerp(from.side, to.side, t), std::lerp(from.height, to.height, t) };
	}

	inline bool Through(Point from, Point to, float width, float height, bool walkingInside)
	{
		if (from.depth >= 0.f) {
			// A camera cast starts at the head. Match the passage beside the
			// player that UpdateMerged accepts, including the top of the door.
			return walkingInside || (from.depth <= 320.f && std::abs(from.side) <= width + 40.f &&
				std::abs(from.height) <= height + 10.f);
		}
		if (to.depth <= 0.f) return false;
		const auto hit = Entry(from, to);
		return std::abs(hit.side) <= width && std::abs(hit.height) <= height;
	}

	// Fraction of the horizontal camera arm to retract. The old endpoint
	// test switched the entire correction on and off while orbiting a jamb.
	// Keep full protection through the opening, fading only outside it.
	inline float Pull(Point feet, Point eye, float width, float height)
	{
		constexpr float margin = 8.f;
		if (eye.depth <= -margin || eye.depth <= feet.depth || feet.depth > 60.f ||
		    feet.height > 0.f || feet.height < -height - 64.f) return 0.f;
		const auto hit = Entry(feet, eye);
		const float beyond = std::max(std::abs(hit.side) - width, std::abs(hit.height) - height);
		const float t = std::clamp((beyond - 10.f) / 50.f, 0.f, 1.f);
		const float stop = std::min(1.f, (eye.depth + margin) / (eye.depth - feet.depth));
		return stop * (1.f - t) * (1.f - t) * (1.f + 2.f * t);
	}
}
