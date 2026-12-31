// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

// F3670, logging only. Skyrim stopped twice (reports 1377, 1437) in its update of the world's lights (ID 106335 + 0x1CF):
// a light in the list of lights to look at again was already freed. These parts say who put it there. No game type in here,
// so windows/Tests/DeadLightTest.cpp runs them without the game.
namespace Portal::DeadLight
{
	struct Read
	{
		std::uint64_t first;     // a live light: its vtable; a freed one: the heap's link to the next free block
		std::uint32_t refCount;  // a live light always has an owner
		bool          read;
	};
	// The light may already be freed, so it is read through SEH: a page that is gone is reported, not a crash.
	inline Read Look(const void* a_light)
	{
		__try {
			const auto* at = reinterpret_cast<const volatile std::uint8_t*>(a_light);
			return { *reinterpret_cast<const volatile std::uint64_t*>(at), *reinterpret_cast<const volatile std::uint32_t*>(at + 8), true };
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return { 0, 0, false };
		}
	}
	// Freed: nobody owns it, or its memory already holds something that is no counted object (report 1036: count 0,
	// first eight bytes the heap's link). A live light, whichever scene or list holds it, is never this.
	inline bool Freed(const Read& a_light)
	{
		return !a_light.read || a_light.refCount == 0 || a_light.first == 0 || a_light.refCount > 0x10000;
	}

	// The last lights we took out of the game's add queue: addresses and text, nothing is kept alive. Any thread.
	class Taken
	{
	public:
		void Add(const void* a_light, std::string a_what)
		{
			const std::scoped_lock locker(lock);
			entries[next++ % entries.size()] = { a_light, std::move(a_what), std::chrono::steady_clock::now() };
		}
		// The newest entry: the heap gives the same address out again.
		std::string Before(const void* a_light) const
		{
			const std::scoped_lock locker(lock);
			for (std::size_t i = 0; i < std::min(next, entries.size()); ++i) {
				const auto& entry = entries[(next - 1 - i) % entries.size()];
				if (entry.light == a_light) {
					return entry.what + ", " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - entry.when).count()) + " ms ago";
				}
			}
			return "never taken by us out of the add queue";
		}

	private:
		struct Entry
		{
			const void*                           light = nullptr;
			std::string                           what;
			std::chrono::steady_clock::time_point when{};
		};
		mutable std::mutex     lock;
		std::array<Entry, 256> entries;
		std::size_t            next = 0;
	};

	// One line a second for each key, for as long as the game runs: a fixed number of lines was used up long before the crash.
	class OncePerSecond
	{
	public:
		bool operator()(std::uint32_t a_key, std::chrono::steady_clock::time_point a_now = std::chrono::steady_clock::now())
		{
			for (auto& [key, when] : last) {
				if (key == a_key && a_now - when < std::chrono::seconds(1)) {
					return false;
				}
			}
			auto& oldest = *std::ranges::min_element(last, {}, [&](const auto& a) { return a.key == a_key ? std::chrono::steady_clock::time_point::min() : a.when; });
			oldest = { a_key, a_now };
			return true;
		}

	private:
		struct Line
		{
			std::uint32_t                         key = 0xFFFFFFFF;
			std::chrono::steady_clock::time_point when{};
		};
		std::array<Line, 64> last;
	};
}
