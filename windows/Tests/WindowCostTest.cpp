// SPDX-License-Identifier: GPL-3.0-or-later
// Which kept rooms get their physics (card F3559). From an x64 Visual Studio prompt, in windows/:
//   cl /nologo /std:c++latest /EHsc /utf-8 /W4 /I Live/src Tests/WindowCostTest.cpp
#include <cstdio>
#include "Portal/WindowCost.h"
static int failed = 0;
static void Check(bool a_ok, const char* a_what)
{
	std::printf("%s  %s\n", a_ok ? "ok  " : "FAIL", a_what);
	failed += !a_ok;
}
int main()
{
	using Portal::WindowCost;
	constexpr double dt = 0.048;  // report 1295: 48 ms a frame, four rooms kept, one of them in a window
	{
		WindowCost cost;
		int steps = 0, asked = 0, frames = 0;
		for (double t = 100; t < 160; t += dt, ++frames) {
			cost.Drawn(1, t);
			for (std::uint32_t id = 1; id <= 4; ++id) steps += cost.Needed(id, t, [&] { ++asked; return false; });
		}
		const double rooms = static_cast<double>(steps) / frames;
		std::printf("      rooms stepped a frame: %.2f (before: 4.00), looks: %d in %d frames\n", rooms, asked, frames);
		Check(rooms < 1.4, "report 1295: only the room in the window and the ones still settling are stepped");
		Check(asked < frames, "the unseen rooms are not looked through on every frame");
	}
	{
		WindowCost cost;
		bool walking = false, still = true;
		int whileWalking = 0, walkFrames = 0;
		for (double t = 0; t < 30; t += dt) {
			walking = t > 10 && t < 15;
			const bool step = cost.Needed(7, t, [&] { return walking; });
			if (t < WindowCost::kSettle && !step) still = false;
			if (t > 10.3 && t < 15) { ++walkFrames; whileWalking += step; }
			if (t > 6 && t < 10 && step) still = false;
			if (t > 16.3 && step) still = false;
		}
		Check(still, "an unseen room settles first, then rests");
		Check(whileWalking == walkFrames, "somebody walking in an unseen room is never stopped");
	}
	{
		WindowCost cost;
		for (double t = 0; t < 20; t += dt) cost.Needed(9, t, [] { return false; });
		Check(!cost.Needed(9, 20.05, [] { return false; }), "resting");
		cost.Drawn(9, 20.1);
		Check(cost.Needed(9, 20.1, [] { return false; }), "back in the window: it runs again the same frame");
		for (double t = 30; t < 34; t += dt) if (!cost.Needed(9, t, [] { return false; })) { Check(false, "back after a while: it settles again"); break; }
	}
	{
		WindowCost cost;
		std::string line;
		int lines = 0;
		for (double t = 1; t < 125; t += dt) {
			cost.Views(2, 3.5);
			if (auto s = cost.Frame(t, 4, 1, 1.2); !s.empty()) { line = s; ++lines; }
		}
		std::printf("      %s\n", line.c_str());
		Check(lines == 2, "one line a minute, not one a frame");
		Check(line.find("2 = 48.0 ms") != std::string::npos, "frame time by windows drawn");
	}
	return failed != 0;
}
