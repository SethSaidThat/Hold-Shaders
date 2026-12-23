#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace Portal::DoorwayExposure
{
	using Clock = std::chrono::steady_clock;

	// The GPU meter reads back several frames late. Date each sample when drawn,
	// not when it becomes available to the CPU.
	struct Reading
	{
		Clock::time_point stamp{};
		float scene = 0;
		float adapted = 0;

		bool valid() const
		{
			return std::isfinite(scene) && scene > 0.001f && std::isfinite(adapted) && adapted > 0.001f;
		}
	};

	inline std::atomic<Reading> measured{};
	inline std::atomic<float> lightWeight{};
	inline std::atomic<bool> traceLight{};

	// The return view can stream in late or disappear while the player is
	// still on the step. Time an exit from the cell change, never the view.
	struct OutdoorAdaptation
	{
		bool indoors = false, outdoors = false, exited = false;
		Clock::time_point since{};

		void update(bool inside, bool arrival, Clock::time_point now)
		{
			if (inside || !outdoors) {
				exited = !inside && indoors && arrival;
				indoors = inside;
				outdoors = !inside;
				since = now;
			}
		}

		bool settled(Clock::time_point now) const
		{
			return outdoors && now - since >= std::chrono::milliseconds(500);
		}

		float speedFloor(Clock::time_point now) const
		{
			if (!exited || now < since || now - since >= std::chrono::milliseconds(250)) return 0.f;
			// Catch the first bright frame, then hand control back to the
			// destination. Skyrim multiplies speed by frame time.
			const float seconds = std::chrono::duration<float>(now - since).count();
			const float t = seconds / .25f;
			return (1.f - t) * (1.f - t) * (1.f + 2.f * t) / (.001f + seconds);
		}
	};

	// Only cover a normal, short handoff. If the renderer took longer,
	// present the new scene as soon as it is ready. Its own grade still adapts.
	constexpr bool canHoldFrame(Clock::duration age)
	{
		return age >= Clock::duration::zero() && age <= std::chrono::milliseconds(100);
	}

	// A slow exterior frame can still use the last room's light as a
	// reference, even when it is too old to display as an image.
	constexpr bool canMatchLight(Clock::duration age)
	{
		return age >= Clock::duration::zero() && age <= std::chrono::milliseconds(1250);
	}

	// Walking across the boundary of two street cells should not cancel adaptation.
	template <class Cell>
	std::uint32_t space(Cell* cell)
	{
		if (!cell) return 0;
		auto* world = cell->IsInteriorCell() ? nullptr : cell->GetRuntimeData().worldSpace;
		return world ? world->GetFormID() : cell->GetFormID();
	}

	// Time is measured from the first usable frame after the held crossing.
	struct Transition
	{
		Clock::time_point start{}, last{};
		float elapsed = 0, farthest = 0;
		bool active = false;
		void begin(Clock::time_point now)
		{
			start = last = now;
			elapsed = farthest = 0.f;
			active = true;
		}
		float weight(Clock::time_point now, float distance = 0.f)
		{
			if (!active || now < last || now - start > std::chrono::milliseconds(1250)) {
				active = false;
				return 0.f;
			}
			elapsed += std::min(0.055f, std::chrono::duration<float>(now-last).count());
			last = now;
			const float t = std::clamp((elapsed - .025f)/.55f, 0.f, 1.f);
			// At a run, nearby objects leave their original lighting regions
			// quickly. Retire that local correction before it trails the player.
			// The whole-view eye adjustment continues independently.
			farthest = std::max(farthest, distance);
			const float motion = std::clamp((farthest - 6.f)/88.f, 0.f, 1.f);
			const auto fade = [](float v) { return (1.f-v)*(1.f-v)*(1.f+2.f*v); };
			active = t < 1.f && motion < 1.f;
			return fade(t)*fade(motion);
		}
	};

	// Only the final color grade crosses the threshold. The sunlight, depth
	// of field and native HDR history must belong to the destination.
	struct Grade
	{
		std::array<float, 7> values{};
		bool valid() const
		{
			return values[0] > 0 && std::ranges::all_of(values, [](float x) { return std::isfinite(x); });
		}

		template <class T>
		static Grade read(const T& data)
		{
			const auto& c = data.cinematic;
			const auto& t = data.tint;
			return { { c.brightness, c.contrast, c.saturation, t.amount, t.color.red, t.color.green, t.color.blue } };
		}

		template <class T>
		void write(T& data) const
		{
			data.cinematic.brightness = values[0];
			data.cinematic.contrast = values[1];
			data.cinematic.saturation = values[2];
			data.tint.amount = values[3];
			data.tint.color.red = values[4];
			data.tint.color.green = values[5];
			data.tint.color.blue = values[6];
		}
	};

	class Response
	{
	public:
		void reset() { *this = {}; }
		bool active() const { return destination != 0; }

		void begin(std::uint32_t cell, bool fromOutside, bool toOutside,
			Reading previous, Clock::time_point now, Clock::time_point departure = {}, Grade previousGrade = {})
		{
			reset();
			if (departure == Clock::time_point{}) departure = now;
			if (!cell || fromOutside == toOutside || departure > now) return;
			// A slow readback need not discard the valid grade captured at
			// departure. Without a reference keep metered gain neutral.
			metered = previous.valid() && previous.stamp <= departure &&
				departure - previous.stamp <= std::chrono::milliseconds(550);
			if (!metered && !previousGrade.valid()) return;
			destination = cell;
			start = last = gradeTime = now;
			filtered = previousGrade;
			if (!metered) return;
			reference = std::log2(previous.adapted);
			// The view already extends into the destination at the sill. Use it
			// until a measurement from the other side makes it through the queue.
			target = stops(std::log2(previous.scene) - reference);
		}

		float gain(std::uint32_t cell, Reading current, Clock::time_point now)
		{
			if (!active()) return 1.0f;
			// A cell load can take hundreds of milliseconds between two
			// visible frames. Don't spend the whole adjustment on a stalled one.
			const float elapsed = std::chrono::duration<float>(now - start).count();
			if (cell != destination || now < last || elapsed >= 3.f) {
				reset();
				return 1.0f;
			}
			const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.075f);
			age += dt;
			last = now;
			if (metered && current.valid() && current.stamp > start && current.stamp <= now &&
				current.stamp > sampled && current.stamp - start < std::chrono::milliseconds(225) &&
				age < 0.55f && elapsed < 1.0f && samples < 4) {
				sampled = current.stamp;
				// The first arrival frame can be incorrectly lit. It is hidden by
				// the existing flash guard and must not influence exposure either.
				if (++samples > 1) {
					average += (std::log2(current.scene) - reference - average) / (samples - 1);
					const float arrival = stops(average);
					// A delayed first reading should still get time to settle. Cap
					// the allowance so a stalled frame cannot prolong the effect.
					if (std::abs(target) < 0.06f && std::abs(arrival) > 0.06f && allowance == 0) allowance = std::min(age, 0.17f);
					target = arrival;
				}
			}
			// Recover more slowly in shade. Limit the initial change and also
			// smooth a late reading, without following head turns after entry.
			const float hold = 0.10f + allowance;
			const float end = target < 0 ? 1.55f : 0.95f + allowance;
			const float t = std::clamp((age - hold) / (end - hold), 0.0f, 1.0f);
			if (t >= 1.0f) {
				reset();
				return 1.0f;
			}
			offset += std::clamp((target - offset) * -std::expm1(-dt / 0.09f), -dt, dt);
			return std::exp2(offset * (1.0f - t * t * (3.0f - 2.0f * t)));
		}

		// Follow changes made by the game *after* it switches cells, too.
		// On a cold arrival the destination grade can arrive several frames late.
		Grade smooth(Grade native, Clock::time_point now, float strength)
		{
			if (!active() || !native.valid() || now < gradeTime || strength <= 0) return native;
			if (!filtered.valid()) filtered = native;
			const float dt = std::chrono::duration<float>(now - gradeTime).count();
			gradeTime = now;
			// Let the engine settle its temporary first-frame defaults.
			const float follow = -std::expm1(-std::min(dt, 0.065f) / (age < 0.25f ? 0.32f : 0.22f));
			const float t = std::clamp((age - 0.50f) / 0.45f, 0.f, 1.f);
			const float weight = strength * (1.f - t * t * (3.f - 2.f * t));
			for (std::size_t i = 0; i < filtered.values.size(); ++i) {
				auto& v = filtered.values[i];
				v = std::lerp(v, native.values[i], follow);
				native.values[i] = std::lerp(native.values[i], v, weight);
			}
			return native;
		}

	private:
		static float stops(float difference)
		{
			// Ignore small fluctuations and cap glare even outside in snow.
			const float scale = std::max(std::abs(difference) - 0.12f, 0.0f) * 0.34f;
			return std::clamp(std::copysign(scale, difference), -0.36f, 0.24f);
		}

		Clock::time_point start{}, last{}, sampled{}, gradeTime{};
		Grade filtered{};
		std::uint32_t destination = 0;
		bool metered = false;
		int samples = 0;
		float age = 0;
		float reference = 0;
		float target = 0;
		float average = 0;
		float allowance = 0;
		float offset = 0;
	};

	// Only the player update and confirmed seamless arrivals own this state.
	inline Response response;
}
