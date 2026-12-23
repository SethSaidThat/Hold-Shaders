#pragma once

#include <cstdint>

namespace Portal::ActorPolicy
{
	// Indoor coordinates belong to a cell. Exterior grid coordinates are only
	// meaningful within a particular worldspace.
	struct Space
	{
		std::uint32_t room{};
		std::uint32_t world{};

		constexpr bool operator==(const Space&) const = default;
		constexpr explicit operator bool() const { return (room != 0) != (world != 0); }
	};

	struct Passage
	{
		Space         here, there;
		std::uint32_t door, linked, generation;

		constexpr bool operator==(const Passage&) const = default;
		constexpr bool Valid() const
		{
			return here && there && here != there && (here.room || there.room) && door && linked && door != linked;
		}
		constexpr bool Connects(Space before, Space after) const
		{
			return Valid() && ((before == here && after == there) || (before == there && after == here));
		}
	};

	// The engine has already crossed the NPC. Only smooth the short stretch
	// between the two door markers. Scripted moves can end anywhere.
	constexpr bool ShortWalk(float approach, float exit, float distance, float heightChange)
	{
		return approach >= 0.f && approach < 200.f && exit >= 0.f && exit < 260.f &&
		       distance >= 0.f && distance < 400.f && heightChange >= 0.f && heightChange < 112.f;
	}

	constexpr bool CanContinue(const Passage& old, const Passage& active, Space expected, Space current, float drift)
	{
		return old.Valid() && old == active && expected == current && (expected == old.here || expected == old.there) &&
		       drift >= 0.f && drift < 70.f;
	}

	constexpr bool Resident(std::uint32_t actualCell, std::uint32_t targetCell, std::uint32_t persistent,
		std::uint32_t actualWorld, std::uint32_t targetWorld)
	{
		return actualCell && targetCell && targetWorld && actualWorld == targetWorld &&
		       (actualCell == targetCell || actualCell == persistent);
	}
}
