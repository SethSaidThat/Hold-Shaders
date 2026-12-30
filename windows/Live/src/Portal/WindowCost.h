// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Hold Windows (card F3559, report 1295): what the kept rooms cost a frame, and which of them still
// need their physics. In Whiterun four rooms were kept near the player and all four were stepped on
// every frame, about 5 ms on the main thread, whether a window showed them or not.
#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Portal
{
	class WindowCost
	{
	public:
		static constexpr double kSettle = 5.0;  // a room's loose things come to rest after it is attached
		static constexpr double kUnseen = 1.0;  // stepped on this long after no window shows it
		static constexpr double kLook = 0.25;   // how often an unseen room is asked if somebody walks there
		static constexpr double kReport = 60.0;
		static constexpr int    kViews = 7;     // 0 to 6 windows drawn (MaxViews is 6 at most)

		// The render pass: a window shows this room (or its door's own view does).
		void Drawn(std::uint32_t a_cell, double a_now)
		{
			std::scoped_lock lock(mutex);
			rooms[a_cell].drawn = a_now;
		}
		// a_shadows: how often the sun's shadow maps were drawn for them (WindowShadows.h), in a_shadowMs of a_ms.
		void Views(int a_count, double a_ms, int a_shadows = 0, double a_shadowMs = 0.0)
		{
			std::scoped_lock lock(mutex);
			views = std::clamp(a_count, 0, kViews - 1);
			drawMs = a_ms;
			shadows = a_shadows;
			shadowMs = a_shadowMs;
		}

		// Is this interior's physics needed now? a_moving is only asked for a room nobody sees: people
		// walk with the physics, and somebody on the way to the door must get there.
		template <class Moving>
		bool Needed(std::uint32_t a_cell, double a_now, Moving&& a_moving)
		{
			std::scoped_lock lock(mutex);
			auto& room = rooms[a_cell];
			if (a_now - room.asked > 2.0) room.since = a_now;  // new, or back after a while
			room.asked = a_now;
			if (a_now - room.since < kSettle || a_now - room.drawn < kUnseen) return true;
			if (a_now - room.looked >= kLook) {
				room.looked = a_now;
				if (a_moving()) room.walked = a_now;
			}
			return a_now - room.walked < kUnseen;
		}

		// F2599: one kept room or street ran its physics. a_pieces: about how many small steps the game took for it.
		void Stepped(std::uint32_t a_cell, double a_ms, double a_pieces)
		{
			std::scoped_lock lock(mutex);
			auto& cost = costs[a_cell];
			++cost.times;
			cost.ms += a_ms;
			cost.pieces += a_pieces;
		}

		// Once a frame, after the kept rooms were stepped. A line for the log now and then, else empty.
		std::string Frame(double a_now, int a_kept, int a_stepped, double a_stepMs)
		{
			std::scoped_lock lock(mutex);
			const double frame = a_now - last;
			last = a_now;
			const int shown = std::exchange(views, 0);
			const double drew = std::exchange(drawMs, 0.0);
			const int shaded = std::exchange(shadows, 0);
			const double shadeMs = std::exchange(shadowMs, 0.0);
			if (frame <= 0.0 || frame > 0.25) return {};  // a menu, a loading screen, the first frame
			++sum.frames;
			sum.seconds += frame;
			sum.kept += a_kept;
			sum.stepped += a_stepped;
			sum.step += a_stepMs;
			sum.most = std::max(sum.most, a_stepMs);
			sum.draw += drew;
			sum.shadows += shaded;
			sum.shade += shadeMs;
			++sum.count[shown];
			sum.time[shown] += frame;
			if (sum.seconds < kReport) return {};
			const auto done = std::exchange(sum, {});
			const auto ran = std::exchange(costs, {});
			std::erase_if(rooms, [&](const auto& a_entry) { return a_now - std::max(a_entry.second.asked, a_entry.second.drawn) > kReport; });
			if (!done.kept) return {};
			const double n = static_cast<double>(done.frames);
			std::string line = std::format("cost over {} frames: {:.1f} ms a frame | rooms kept {:.1f}, physics run for {:.1f} of them, {:.2f} ms (most {:.1f}) | drawing the windows {:.2f} ms on the processor, {:.2f} ms of it for {:.1f} pairs of sun shadow maps | frame time by windows drawn:",
				done.frames, 1000.0 * done.seconds / n, done.kept / n, done.stepped / n, done.step / n, done.most, done.draw / n, done.shade / n, done.shadows / n);
			for (int i = 0; i < kViews; ++i) {
				if (done.count[i]) line += std::format(" {} = {:.1f} ms ({} frames)", i, 1000.0 * done.time[i] / done.count[i], done.count[i]);
			}
			std::vector<std::pair<std::uint32_t, Cost>> dearest(ran.begin(), ran.end());
			std::ranges::sort(dearest, [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
			if (dearest.size() > 4) dearest.resize(4);
			if (!dearest.empty()) line += " | physics by place:";
			for (const auto& [cell, cost] : dearest) {
				const double times = static_cast<double>(cost.times);
				line += std::format(" {:08X} {:.2f} ms in {:.1f} small steps ({} times)", cell, cost.ms / times, cost.pieces / times, cost.times);
			}
			return line;
		}

	private:
		struct Cost
		{
			std::uint64_t times = 0;
			double        ms = 0, pieces = 0;
		};
		struct Room
		{
			double since = -1e9, asked = -1e9, drawn = -1e9, looked = -1e9, walked = -1e9;
		};
		struct Sum
		{
			std::uint64_t                frames = 0, kept = 0, stepped = 0, shadows = 0;
			double                       seconds = 0, step = 0, most = 0, draw = 0, shade = 0;
			std::array<std::uint64_t, kViews> count{};
			std::array<double, kViews>        time{};
		};
		std::mutex                              mutex;
		std::unordered_map<std::uint32_t, Room> rooms;
		std::unordered_map<std::uint32_t, Cost> costs;
		Sum                                     sum;
		double                                  last = -1e9, drawMs = 0, shadowMs = 0;
		int                                     views = 0, shadows = 0;
	};

	inline WindowCost windowCost;
}
