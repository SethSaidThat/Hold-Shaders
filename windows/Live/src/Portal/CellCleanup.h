#pragma once

#include <algorithm>
#include <span>
#include <vector>
#include <cstdint>
#include <unordered_set>
#include <utility>

namespace Portal::CellCleanup
{
	// Rooms previewed before loading a different game need one native attach
	// before their lighting and visibility can safely be handed over again.
	// Store only form IDs. A cell address may be reused by another save.
	class RoomHistory
	{
	public:
		void Preview(std::uint32_t a_id) { previews.insert(a_id); }

		void ChangeWorld()
		{
			rebuild.merge(previews);
			previews.clear();
		}

		bool NeedsAttach(std::uint32_t a_id) const { return rebuild.contains(a_id); }
		void Attached(std::uint32_t a_id) { rebuild.erase(a_id); }

	private:
		std::unordered_set<std::uint32_t> previews;
		std::unordered_set<std::uint32_t> rebuild;
	};

	// A preview can leave actors in adjacent detached cells. Track the
	// affected worldspaces by form ID, never pointers across save loads.
	class ExteriorHistory
	{
	public:
		void Preview(std::uint32_t a_world) { if (a_world) worlds.insert(a_world); }
		auto Take() { return std::exchange(worlds, {}); }
		void Clear() { worlds.clear(); }

	private:
		std::unordered_set<std::uint32_t> worlds;
	};

	// One room out of the buffer of recent interiors, the older ones after it
	// moved up, as the engine keeps them. False: it isn't in there.
	template <class Cell>
	bool TakeOut(std::span<Cell*> a_buffer, const Cell* a_cell)
	{
		const auto entry = a_cell ? std::ranges::find(a_buffer, a_cell) : a_buffer.end();
		if (entry == a_buffer.end()) return false;
		std::move(entry + 1, a_buffer.end(), entry);
		a_buffer.back() = nullptr;
		return true;
	}

	// Only remove buffer entries for cells we will unload. The engine stops at
	// the first empty buffer slot, but its grid can have gaps anywhere.
	template <class Cell>
	std::size_t Prepare(std::vector<Cell*>& a_detached, std::span<Cell* const> a_grid, std::span<Cell*> a_buffer)
	{
		const auto retained = std::erase_if(a_detached, [&](Cell* a_cell) {
			return std::ranges::find(a_grid, a_cell) != a_grid.end();
		});
		// Preserve the engine's buffer byte-for-byte when no slot belongs
		// to this cleanup, including holes and trailing entries.
		if (a_detached.empty() || std::ranges::none_of(a_buffer, [&](Cell* a_cell) {
			return a_cell && std::ranges::find(a_detached, a_cell) != a_detached.end();
		})) return retained;
		auto kept = a_buffer.begin();
		for (auto* cell : a_buffer) {
			if (cell && std::ranges::find(a_detached, cell) == a_detached.end()) {
				*kept++ = cell;
			}
		}
		std::fill(kept, a_buffer.end(), nullptr);
		return retained;
	}
}
