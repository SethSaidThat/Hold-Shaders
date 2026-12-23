#pragma once

#include <chrono>

namespace Portal
{
	// A street attaches the door's cell and its neighbours. A large first
	// batch can stay unchanged for several seconds before draining quickly.
	// This watchdog only decides when to abandon the view, never when to draw.
	class StreetStreaming
	{
	public:
		using Duration = std::chrono::steady_clock::duration;

		template <class Cells>
		bool TimedOut(Duration elapsed, const Cells& cells, bool settling = false)
		{
			using namespace std::chrono_literals;
			if (elapsed >= 45s) return true;  // Bound repeated batches and queue churn.
			const auto previous = lastCheck;
			lastCheck = elapsed;
			int total = 0;
			int critical = 0;
			for (auto* cell : cells) {
				const auto* data = cell->GetRuntimeData().loadedData;
				if (!data) return elapsed >= 8s;
				const int normal = data->queuedRefCount;
				const int urgent = data->criticalQueuedRefCount;
				if (normal < 0 || urgent < 0) return elapsed >= 8s;
				total += normal + urgent;
				critical += urgent;
			}
			// Work may move between queues. New work by itself doesn't
			// renew the deadline, and an empty queue only counts once.
			if (total < previousTotal || critical < previousCritical) lastDrain = elapsed;
			previousTotal = total;
			previousCritical = critical;
			// Player updates can stop during free camera or menus. The street
			// still needs active ticks for the quiet period and late models.
			// Give an already quiet grid one bounded chance to finish.
			const auto deadline = lastDrain > 4s ? lastDrain + 8s : 12s;
			const bool clear = settling && total == 0;
			if (!clear) {
				settleUntil = {};
			} else if (!resumed && previous > Duration::zero() && previous < deadline &&
			           elapsed - previous >= 1s && elapsed + 2500ms > deadline) {
				resumed = true;
				settleUntil = elapsed + 2500ms;
			}
			return elapsed >= deadline && elapsed >= settleUntil;
		}

	private:
		int previousTotal = 0;
		int previousCritical = 0;
		Duration lastDrain{};
		Duration lastCheck{};
		Duration settleUntil{};
		bool resumed{};
	};
}
