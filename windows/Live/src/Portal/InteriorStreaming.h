// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <chrono>

namespace Portal
{
	// The manager checks timeouts before Update advances the quiet period.
	// Menus and free camera can suspend those updates across the deadline.
	class InteriorStreaming
	{
	public:
		using Duration = std::chrono::steady_clock::duration;

		template <class Queue>
		bool TimedOut(Duration elapsed, const Queue* loaded, int lastQueued, float stuckSeconds, float quietSeconds, bool background = false)
		{
			using namespace std::chrono_literals;
			const auto previous = lastCheck;
			lastCheck = elapsed;
			if (elapsed < 8s) return false;
			// A pause can end just before the cutoff, too. Only borrow
			// settling time once, and lose it as soon as work returns.
			if (elapsed > 10s) {
				// A background room can attach on the very last tick
				// before a pause. It still needs its full quiet period.
				const bool clear = loaded && lastQueued == 0 && (background || quietSeconds > 0.f) &&
				                   loaded->queuedRefCount == 0 && loaded->criticalQueuedRefCount == 0;
				if (clear && !resumed && previous < 12s && elapsed - previous >= 1s) {
					resumed = true;
					settleUntil = elapsed + 2s;
				} else if (!clear) {
					settleUntil = {};
				}
			}
			if (elapsed < 12s) {
				const bool settling = quietSeconds > 0.f || (lastQueued > 0 && (stuckSeconds < 2.f || lastQueued >= 128));
				return !settling && (!loaded || loaded->criticalQueuedRefCount != 0);
			}
			return elapsed >= settleUntil;
		}

	private:
		Duration lastCheck{};
		Duration settleUntil{};
		bool resumed{};
	};
}
