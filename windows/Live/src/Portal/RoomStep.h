// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Hold Windows (card F2599, report 1369): what one step of a kept room's or street's physics really is. The game's per-frame
// step (bhkWorld vfunc 0x32, ID 77851) doesn't run once a frame: it walks the frame's time in small steps of fMaxTime (1/60 of
// a second, ID 389091, set each frame by ID 77850) and takes up to three of them. So a frame of 42 ms pays 2.5 small steps and
// one of 50 ms or more pays three, for every kept room, and the slowest PC pays the most. In big fights the game itself takes
// steps of 1/30 (fMaxTimeComplex, one a frame). What stands behind glass gets that length: the same time passes, in fewer steps.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>

namespace Portal
{
	inline constexpr float kLongestStep = 1.0f / 30.0f;  // fMaxTimeComplex as the game ships it

	// How long the small steps are for a room behind glass. a_frame: the time this frame covers, a_step: the game's own small step.
	// Never shorter than the game's, never over 1/30, and whole steps make the frame, so no time is lost.
	[[nodiscard]] inline float RoomStep(float a_frame, float a_step)
	{
		if (!(a_frame > 0.0f) || !(a_step > 0.0f) || a_frame > 0.25f || a_step >= kLongestStep || a_frame <= a_step) return a_step;
		const float steps = std::ceil(a_frame / kLongestStep - 0.001f);
		return std::max(a_step, a_frame / std::max(steps, 1.0f));
	}

	struct StepTimes
	{
		float* frame;  // ID 389089
		float* step;   // ID 389091, 8 bytes behind it
	};

	// Both numbers from the game's own code: the step function reads them one after the other near its start, each with
	// movss xmm0, [rip+x], and leaves when one of them is 0. Anything else there: nothing, and the game's length stays.
	[[nodiscard]] inline std::optional<StepTimes> FindStepTimes(const std::uint8_t* a_function, std::size_t a_length = 0x140)
	{
		static constexpr std::uint8_t load[]{ 0xF3, 0x0F, 0x10, 0x05 };
		static constexpr std::uint8_t compare[]{ 0x0F, 0x2F };  // comiss
		const std::uint8_t* found[2]{};
		int count = 0;
		for (std::size_t i = 0; i + 10 <= a_length && count < 2; ++i) {
			if (std::memcmp(a_function + i, load, sizeof(load)) == 0 && std::memcmp(a_function + i + 8, compare, sizeof(compare)) == 0) {
				std::int32_t offset;
				std::memcpy(&offset, a_function + i + 4, sizeof(offset));
				found[count++] = a_function + i + 8 + offset;
			}
		}
		if (count != 2 || found[1] - found[0] != 8) return std::nullopt;
		return StepTimes{ reinterpret_cast<float*>(const_cast<std::uint8_t*>(found[0])), reinterpret_cast<float*>(const_cast<std::uint8_t*>(found[1])) };
	}

	// Holds the longer step for one kept world and puts the game's own back.
	class LongerStep
	{
	public:
		explicit LongerStep(const std::optional<StepTimes>& a_times) :
			step(a_times ? a_times->step : nullptr), own(step ? *step : 0.0f)
		{
			if (!step) return;
			const float longer = RoomStep(*a_times->frame, own);
			pieces = longer > 0.0f ? *a_times->frame / longer : 0.0f;
			*step = longer;
		}
		~LongerStep() { if (step) *step = own; }
		LongerStep(const LongerStep&) = delete;
		LongerStep& operator=(const LongerStep&) = delete;
		[[nodiscard]] float Small() const { return pieces; }  // about how many small steps this one takes

	private:
		float* step;
		float  own, pieces = 0.0f;
	};
}
