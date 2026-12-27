// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cfloat>
#include <cwctype>
#include <string_view>
#include <vector>

namespace Portal
{
	// What is left of the PC's memory, in GB. A value that couldn't be read
	// stays as it is here, and then never holds a view back.
	struct MemoryReading
	{
		float left = FLT_MAX;   // what Windows can still hand out (RAM and page file)
		float cardUsed = 0.f;   // the graphics card, by the game
		float cardBudget = 0.f; // what Windows gives the game of the card
	};

	// A street behind glass is nine cells at full detail: 5.7 GB in Riverwood
	// with 4K textures (F3272). A room is 0.5 to 1 GB. Before one is loaded there
	// must be room for it and some to spare, and close to the end the rooms go.
	// The windows then show their ordinary glass until there is room again.
	class MemoryRoom
	{
	public:
		static constexpr float kStreet = 10.f;
		static constexpr float kRoom = 7.f;
		static constexpr float kSwap = 5.f;
		static constexpr int   kStreetCells = 9;
		static constexpr float kLow = 4.f;
		static constexpr int   kRoomsOnFullCard = 2;

		void Read(const MemoryReading& a_now)
		{
			now = a_now;
			if (!(now.cardBudget > 0.f)) {
				cardFull = false;
			} else if (now.cardUsed > now.cardBudget) {
				cardFull = true;
			} else if (now.cardUsed < now.cardBudget * .85f) {
				cardFull = false;
			}
		}

		const MemoryReading& Now() const { return now; }
		bool CardFull() const { return cardFull; }
		// Going back to a street, or in from it, most of its cells are often still
		// loaded and cost nothing more. Only the ones to load have to fit.
		bool Street(int a_toLoad) const
		{
			const int cells = std::clamp(a_toLoad, 0, kStreetCells);
			return now.left >= kLow + (kStreet - kLow) * static_cast<float>(cells) / static_cast<float>(kStreetCells);
		}
		// How many rooms may be loaded at once. A full card keeps the nearest.
		int Rooms(int a_setting) const { return cardFull ? std::min(a_setting, kRoomsOnFullCard) : a_setting; }
		bool AnotherRoom() const { return now.left >= kRoom; }
		// A nearer room in place of a farther one: a little over the line where rooms go.
		bool OtherRoom() const { return now.left >= kSwap; }
		bool LetOneGo(int a_held, int a_setting) const { return a_held > 0 && (now.left < kLow || a_held > Rooms(a_setting)); }
		// Skyrim keeps the last few rooms loaded after they were let go. Short
		// of memory, they are unloaded without waiting for others to push them out.
		bool Tidy() const { return now.left < kStreet; }

	private:
		MemoryReading now;
		bool          cardFull = false;
	};

	// One line of Windows' own page file setting: "?:\pagefile.sys" (Windows
	// decides), "c:\pagefile.sys 0 0" (the same, for that drive), or a first
	// and a largest size in MB.
	struct PageFileSetting
	{
		wchar_t drive = 0;  // 0: any, Windows decides
		float   most = 0.f; // GB; 0: Windows decides
	};

	inline PageFileSetting ReadPageFile(std::wstring_view a_line)
	{
		PageFileSetting out;
		if (a_line.size() >= 2 && a_line[1] == L':' && a_line[0] != L'?') out.drive = static_cast<wchar_t>(std::towupper(a_line[0]));
		const auto end = a_line.find_last_not_of(L" \t");
		if (end == std::wstring_view::npos) return out;
		a_line = a_line.substr(0, end + 1);
		const auto space = a_line.find_last_of(L" \t");
		if (space == std::wstring_view::npos) return out;
		double value = 0.;
		for (const auto c : a_line.substr(space + 1)) {
			if (c < L'0' || c > L'9') return out;
			value = value * 10. + (c - L'0');
		}
		out.most = static_cast<float>(value / 1024.);
		return out;
	}

	// The largest a page file Windows sizes itself gets: three times the RAM (4 GB
	// at least), an eighth of the drive at most, and never more than the drive holds.
	inline float LargestPageFile(float a_setting, float a_ram, float a_driveSize, float a_driveFree, float a_current)
	{
		const float most = a_setting > 0.f ? a_setting : std::min(std::max(3.f * a_ram, 4.f), a_driveSize / 8.f);
		return std::max(a_current, std::min(most, a_current + std::max(0.f, a_driveFree - 1.f)));
	}
}
