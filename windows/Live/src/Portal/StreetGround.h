#pragma once

#include <cstdint>
#include <cmath>
#include <optional>

namespace RE
{
	class TESObjectCELL;
	class NiPoint3;
}

namespace Portal::StreetGround
{
	struct Grid { int x, y; };

	template <class Keep>
	bool KeepFooting(float x, float y, Keep keep)
	{
		// A walker can cross a boundary before the far cells attach.
		// Only project positions that can reach a signed 16-bit grid.
		constexpr float limit = 32768.f * 4096.f;
		if (!(x >= -limit && x < limit && y >= -limit && y < limit)) return false;
		const auto tile = [](float p) { return static_cast<int>(std::floor(p / 4096.f)); };
		constexpr float margin = 192.f;
		for (int i = tile(x - margin); i <= tile(x + margin); ++i)
			for (int j = tile(y - margin); j <= tile(y + margin); ++j) keep(i, j);
		return true;
	}

	// The AI can advance a reference before its controller moves. Keep
	// the ground under both positions until Skyrim has taken the street.
	template <class Controller, class World, class Position, class Keep>
	bool KeepControllerFooting(Controller* controller, World* street, Position position, Keep keep)
	{
		if (!street) return false;
		if (!controller || controller->GetHavokWorld() != street) return true;
		const auto feet = position(controller);
		return std::isfinite(feet.z) && KeepFooting(feet.x, feet.y, keep);
	}

	// Only the main thread inspects the player grid. An invalid length
	// must not be used for pointer arithmetic or speculative loading.
	constexpr std::uint32_t kLargestGrid = 127;

	template <class Cell>
	constexpr bool EmptyGrid(Cell* const* cells, std::uint32_t width)
	{
		if (!cells || !width || width > kLargestGrid) return true;
		for (std::uint32_t i = 0; i < width * width; ++i) {
			if (cells[i]) return false;
		}
		return true;
	}

	constexpr bool Covers(Grid center, int radius, Grid at)
	{
		if (radius < 0) return false;
		const auto dx = static_cast<std::int64_t>(at.x) - center.x;
		const auto dy = static_cast<std::int64_t>(at.y) - center.y;
		return dx >= -radius && dx <= radius && dy >= -radius && dy <= radius;
	}

	// Only the distant perimeter can stream in after a schedule change.
	// Keep the doorway, its neighbours and supporting geometry together.
	constexpr bool StreamAfterSleep(Grid center, int radius, Grid cell, bool nativeRead, bool occupied)
	{
		return !nativeRead && !occupied && radius >= 2 && Covers(center, radius, cell) &&
		       !Covers(center, radius - 1, cell);
	}

	// The unfiltered RNAM map stores a count followed by IDs. Leave a
	// receiving cell to Skyrim if a large object extends into the street
	// from beyond the future player grid. No reference or task is retained.
	template <class Lookup>
	constexpr bool NeedsNativeRead(Grid center, int radius, const std::uint32_t* refs, Lookup owner)
	{
		if (!refs || !refs[0]) return false;
		if (refs[0] > 65535) return true;
		for (std::uint32_t i = 1; i <= refs[0]; ++i) {
			const auto cell = owner(refs[i]);
			if (cell && !Covers(center, radius, *cell)) return true;
		}
		return false;
	}

	// These vanilla street meshes span a grid boundary. Include the owning
	// cell only when the view covers the borrowed floor without its owner.
	// Always test against the original grid, never an expanded radius.
	constexpr std::optional<Grid> FloorOwner(std::uint32_t world, Grid center, int radius)
	{
		struct Overlap { std::uint32_t world; Grid floor, owner; };
		constexpr Overlap overlaps[]{
			{ 0x1A26F, { 6, -1 }, { 6, 0 } },      // Whiterun, WRTerCloud01
			{ 0x37EDF, { -15, 25 }, { -14, 25 } }  // Solitude, SolitudeBase
		};
		for (const auto& entry : overlaps) {
			if (entry.world == world && Covers(center, radius, entry.floor) && !Covers(center, radius, entry.owner)) return entry.owner;
		}
		return std::nullopt;
	}

	// The Solitude patrol turns at the north edge of SolitudeBase.
	// Two paths cross into the same corner from the west and south.
	// Keep the corner only for a view spanning those approaches.
	constexpr std::optional<Grid> PatrolCorner(std::uint32_t world, Grid center, int radius)
	{
		constexpr Grid corner{ -14, 26 };
		if (world == 0x37EDF && Covers(center, radius, { -15, 25 }) &&
			Covers(center, radius, { -15, 26 }) && !Covers(center, radius, corner)) return corner;
		return std::nullopt;
	}

	// The renderer must not raise the process level of a street actor
	// until its own actor position has collision in the remote world.
	bool SupportsMarker(RE::TESObjectCELL* cell, const RE::NiPoint3& marker);

	struct Sample
	{
		int hits{}, count{};
		constexpr bool Ready() const { return count > 0 && hits * 4 >= count * 3; }
	};

	enum class Body { Walking, NoController, OtherWorld, Seated, Swimming };

	// Skyrim can keep an actor's scene node after moving its controller
	// elsewhere. Only the body stepped by this world can fall here.
	constexpr Body Classify(bool controller, bool sameWorld, bool seated, bool swimming)
	{
		if (!controller) return Body::NoController;
		if (!sameWorld) return Body::OtherWorld;
		if (seated) return Body::Seated;
		if (swimming) return Body::Swimming;
		return Body::Walking;
	}

	// A foot can straddle a narrow gap between collision triangles. Give
	// the centre trace two seconds to settle first, then require support
	// on opposite sides of the same foot. Never time out into free fall.
	template <class Probe>
	constexpr bool Footing(unsigned attempt, Probe probe)
	{
		return probe(0.f, 0.f) || (attempt > 4 &&
			((probe(-4.f, 0.f) && probe(4.f, 0.f)) ||
			 (probe(0.f, -4.f) && probe(0.f, 4.f))));
	}

	// Loose objects have their scene sync paused. Their stored coordinates
	// can be well above the floor. Use them only on an unoccupied street.
	constexpr bool Supported(Sample people, Sample objects, bool afterWait = false)
	{
		// A majority does not vouch for a single NPC newly placed by
		// a changed schedule. Retry while collision is still streaming.
		if (afterWait && people.count) return people.hits == people.count;
		return people.count ? people.Ready() : objects.Ready();
	}
}
