#pragma once

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <optional>

namespace Portal
{
	// The sleep/wait menu can open and close without a single player update.
	// Keep the pause latched until the main thread has checked the new street.
	// Menu callbacks and Havok workers must never touch the actor lists.
	class TimeSkip
	{
		using Clock = std::chrono::steady_clock;
		mutable std::mutex clockLock;
		std::optional<Clock::time_point> opened;
		Clock::duration paused{};
		enum class Phase { Running, Menu, Recheck, Settling };
		std::atomic<Phase> phase{ Phase::Running };
		std::atomic<bool> pendingStreet{ false };
		float lastHours{};
		bool observed{};
		// Only the player update and teleport on the main thread use this
		// position. Do not retain the world, door or player across a load.
		std::uint32_t arrivalWorld{};
		float arrivalX{}, arrivalY{};

	public:
		enum class Change { None, Cancelled, Advanced };

		// A street window can still be loading when Wait opens. Its room
		// cannot become ready during the pause. Exclude that interval from
		// the loading deadlines, including a cancel between player updates.
		void Menu(bool opening, Clock::time_point now = Clock::now())
		{
			std::scoped_lock guard(clockLock);
			if (opening) {
				if (!opened) opened = now;
			} else if (opened) {
				paused += now - *opened;
				opened.reset();
			}
			phase.store(opening ? Phase::Menu : Phase::Recheck);
		}

		Clock::time_point LoadingNow(Clock::time_point now = Clock::now()) const
		{
			std::scoped_lock guard(clockLock);
			return opened.value_or(now) - paused;
		}

		bool MenuOpen() const { return phase.load() == Phase::Menu; }
		bool Suspended() const { return phase.load() != Phase::Running; }
		bool WaitForStreet(bool inside, bool toExterior) const { return inside && toExterior && pendingStreet.load(); }
		void ReachedExterior(std::uint32_t world = 0, float x = 0.f, float y = 0.f)
		{
			pendingStreet.store(false);
			arrivalWorld = world;
			arrivalX = x;
			arrivalY = y;
		}

		// The edge of a city is still streaming here. While standing at
		// the exit, load on demand instead of pulling in unseen shops.
		// Walking away restores ordinary look-ahead, even on a return trip.
		bool AtArrival(std::uint32_t world, float x, float y)
		{
			if (!arrivalWorld) return false;
			const float dx = x - arrivalX, dy = y - arrivalY;
			if (arrivalWorld != world || !(dx * dx + dy * dy < 450.f * 450.f)) arrivalWorld = 0;
			return arrivalWorld != 0;
		}

		void Forget()
		{
			std::scoped_lock guard(clockLock);
			opened.reset();
			paused = {};
			phase.store(Phase::Running);
			ReachedExterior();
			observed = false;
		}

		// Also catch time advances which bypass the vanilla menu. Calendar
		// hours are cumulative, so crossing midnight is an ordinary frame.
		Change BeginFrame(float hours, float delta, bool indoors = false)
		{
			auto state = phase.load();
			if (state == Phase::Menu) return Change::None;
			// Compare against the last playable frame even if the menu
			// updates the clock in small steps or closes during a pause.
			const bool known = observed && std::isfinite(hours);
			const bool advanced = known && std::abs(hours - lastHours) >= .25f;
			auto change = Change::None;
			if (advanced || state == Phase::Recheck) {
				if (!(delta > 0.f)) {
					phase.compare_exchange_strong(state, Phase::Recheck);
					return Change::None;
				}
				if (!phase.compare_exchange_strong(state, Phase::Settling)) return Change::None;
				change = advanced || !known ? Change::Advanced : Change::Cancelled;
				if (change == Change::Advanced) pendingStreet.store(indoors);
			} else if (state == Phase::Settling && delta > 0.f) {
				phase.compare_exchange_strong(state, Phase::Running);
			}
			lastHours = hours;
			observed = std::isfinite(hours);
			return change;
		}
	};
	inline TimeSkip timeSkip;
}
