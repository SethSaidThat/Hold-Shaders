#pragma once

#include "Portal/ActorPolicy.h"

namespace Portal::DoorPolicy
{
	struct RoomStreaming
	{
		float activate;
		float releaseGap;
		bool  background;
	};

	// The basement and both doors to the Jarl's Quarters share the hall.
	// A released room can still own 3D and queued shadow lights. Never take
	// it straight back as an unseen neighbour of the newly selected door.
	// Match the actual cells so a redirected door keeps its own policy.
	constexpr RoomStreaming Streaming(std::uint32_t from, std::uint32_t to, float reach)
	{
		constexpr auto hall = 0x165A3u;
		constexpr auto wing = [](std::uint32_t cell) { return cell == 0x4A376 || cell == 0x80C6A; };
		if ((from == hall && wing(to)) || (to == hall && wing(from))) {
			return { reach < 750.f ? reach : 750.f, 0.20f, false };
		}
		return { reach, 0.f, true };
	}

	// Only the five original reciprocal pairs leading to Jorrvaskr's hall.
	// An overhaul can redirect one end of an existing door to another cell.
	constexpr bool JorrvaskrPair(std::uint32_t a, std::uint32_t b)
	{
		const auto pair = [=](std::uint32_t room, std::uint32_t other) {
			return (a == room && b == other) || (b == room && a == other);
		};
		return pair(0x165D9, 0x41248) || pair(0x75D7F, 0x1A702) ||   // front
		       pair(0x75D6B, 0x4816B) || pair(0x75D6C, 0x4816A) ||   // yard
		       pair(0x77FA2, 0x794E4);                              // living quarters
	}

	// C00JorrvaskrFight is already running long before the player visits.
	// Let the engine own the hall only while one of its two scenes plays.
	template <class IsPlaying>
	constexpr bool OpeningFight(IsPlaying playing)
	{
		return playing(0xBC0BE) || playing(0xBC0CC);
	}

	template <class IsPlaying>
	constexpr bool FightInProgress(std::uint32_t a, std::uint32_t b, IsPlaying playing)
	{
		return JorrvaskrPair(a, b) && OpeningFight(playing);
	}

	// Protect only the original reciprocal load doors. Never match by the
	// shared Nordic door mesh, a location keyword or the puzzle activators.
	struct QuestProgress
	{
		bool running{};
		std::uint16_t stage{};
	};

	template <class ReadQuest>
	constexpr bool QuestPassage(std::uint32_t a, std::uint32_t b, ReadQuest read)
	{
		const auto pair = [=](std::uint32_t left, std::uint32_t right) {
			return (a == left && b == right) || (b == left && a == right);
		};
		if (pair(0x38DFB, 0x37B0C)) {
			// Arriving in the Sanctum would stream the entire Temple back
			// into it. The keyhole advances MS13 to 50 on a successful turn.
			const auto claw = read(0x39645);
			return claw.running && claw.stage < 50;
		}
		if (pair(0xF5B80, 0x1559B) || pair(0x2A0E9, 0x2A2BF)) {
			// C01 changes the Cairn's enable parents and assigns an observer.
			// The fragment advances the quest to the return objective.
			const auto honor = read(0x6E803);
			return honor.running && honor.stage >= 10 && honor.stage < 40;
		}
		return false;
	}

	// Loading these doorways normally on Wine avoids entering the merged
	// scene during the reported stalls. The player can tune either end.
	struct WineEntrance
	{
		std::uint32_t street;
		std::uint32_t room;
		const char* name;

		constexpr bool Contains(std::uint32_t id) const { return id == street || id == room; }
	};
	inline constexpr WineEntrance wineEntrances[] = {
		{ 0x0003CF65, 0x00015C2A, "Honningbrew Meadery" },
		// The cellar can stream the same hall. For two interiors the lower ID is the settings key.
		{ 0x0003CE78, 0x0003D413, "Honningbrew Meadery (cellar)" },
		{ 0x00070E69, 0x00070E68, "Riverwood Trader" },
		{ 0x0001341F, 0x000133E9, "Riverwood Trader (second entrance)" },
		{ 0x00013424, 0x00013419, "Sleeping Giant Inn" },
	};

	template <class HasOverride>
	constexpr bool UseNormalLoad(const WineEntrance& entry, bool wine, HasOverride hasOverride)
	{
		return wine && !hasOverride(entry.street) && !hasOverride(entry.room);
	}

	// World IDs cover persistent doors even if the street cell has unloaded.
	constexpr bool CityWorld(std::uint32_t id)
	{
		switch (id) {
		case 0x1691D:  // Windhelm
		case 0x16BB4:  // Riften
		case 0x16D71:  // Markarth
		case 0x1A26F:  // Whiterun
		case 0x37EDF:  // Solitude
		case 0x34240:  // Blue Palace wing
		case 0x46033:  // Dragonsreach
			return true;
		default:
			return false;
		}
	}

	// Some dungeons use a fixed exterior grid. Their persistent room
	// markers and temporary contents need to enter the same portal graph.
	// Leave the grid to Skyrim on either side of the door. Ordinary small
	// city worlds and open courtyards still support a street preview.
	template <class World>
	constexpr bool RequiresNativeGrid(const World* world)
	{
		using Flag = typename World::Flag;
		return world && world->flags.all(Flag::kSmallWorld, Flag::kFixedDimensions) &&
		       world->flags.any(Flag::kCantFastTravel, Flag::kNoSky);
	}

	constexpr bool CheckEntrance(ActorPolicy::Space source, ActorPolicy::Space target, bool cityRoom)
	{
		return source && target && source != target && (source.room || target.room) &&
		       !CityWorld(source.world) && !CityWorld(target.world) && !cityRoom;
	}

	// A far door can be an automatic trigger even when the near one has a handle.
	constexpr bool WalkableEnd(bool marker, bool automatic, bool scripted, bool validTransform)
	{
		return !marker && !automatic && !scripted && validTransform;
	}

	// A queued exterior destination names the world, not the persistent cell.
	constexpr bool MatchesTrip(ActorPolicy::Space target, bool valid, std::uint32_t world, std::uint32_t room)
	{
		return valid && target && (world ? target.world == world : target.room == room && room != 0);
	}

	// An activation can redirect travel within the same world, even to a
	// different entrance of the same building. Check the marker as well.
	template <class Trip>
	constexpr bool SameTrip(const Trip& before, const Trip& after)
	{
		return before.isValid && after.isValid && before.world == after.world && before.interior == after.interior &&
		       before.location == after.location && before.angle == after.angle &&
		       before.fastTravelMarker == after.fastTravelMarker && before.furnitureRef == after.furnitureRef &&
		       before.arrivalFunc == after.arrivalFunc && before.arrivalFuncData == after.arrivalFuncData;
	}

	// A camera nudge or a small collision correction at the threshold
	// cannot start another trip back through the same entrance.
	constexpr bool MayCross(bool entrance, bool returning, bool steeringIn)
	{
		return !entrance || !returning || steeringIn;
	}

	// Windhelm's palace gates are buried in the stairs on the street side.
	// Only the two vanilla pairs use the interior threshold and the street
	// landing as anchors. Leave replacements with a different layout alone.
	constexpr bool PalacePair(std::uint32_t street, std::uint32_t room)
	{
		return (street == 0x000C0E2E && room == 0x000C0E2B) ||
		       (street == 0x000C0E2D && room == 0x000C0E2C);
	}

	constexpr bool BuriedSill(float streetHeight, float streetBuried, float roomBuried)
	{
		return streetBuried > 60.0f && streetBuried < streetHeight * 0.5f &&
		       roomBuried > -16.0f && roomBuried < 16.0f;
	}

	// The height check uses an actor's feet. At a tall door they can be
	// more than 200 units below the panel center even on the threshold.
	constexpr bool AtUseHeight(float feetFromCenter, float halfHeight)
	{
		return feetFromCenter < 200.0f && (feetFromCenter > -200.0f || feetFromCenter >= -halfHeight - 16.0f);
	}

	// Both open streets and walled cities have exterior coordinates. They
	// don't share scene graphs, even where the two gates line up on the map.
	constexpr bool MayDisplay(ActorPolicy::Space player, ActorPolicy::Space source,
		ActorPolicy::Space target)
	{
		if (!player || source != player || !target || source == target) {
			return false;
		}
		return source.room || target.room;
	}
}

