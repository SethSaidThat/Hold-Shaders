// SPDX-License-Identifier: GPL-3.0-or-later
// How many physics steps a room behind glass costs in one frame (card F2599, report 1369). From an x64 Visual Studio prompt, in windows/:
//   cl /nologo /std:c++latest /EHsc /utf-8 /W4 /I Live/src Tests/RoomStepTest.cpp && RoomStepTest.exe <SkyrimSE.exe 1.7.104>
#define NOMINMAX
#include <Windows.h>
#include <cstdio>
#include <vector>
#include "Portal/RoomStep.h"
#include "Portal/WindowCost.h"
static int failed = 0;
static void Check(bool a_ok, const char* a_what)
{
	std::printf("%s  %s\n", a_ok ? "ok  " : "FAIL", a_what);
	failed += !a_ok;
}
// ID 77850 and the loop of ID 77851, as read in 1.7.104: the frame's time plus what was left, at most three steps; then whole
// steps until the marker is passed (Havok keeps the part beyond it for the next frame).
struct Game
{
	double left = 0, psi = 0, now = 0;
	float  frame = 0, step = 0;
	int    taken = 0;
	void Timing(double a_dt)
	{
		step = 1.0f / 60.0f;
		const double all = left + a_dt;
		frame = static_cast<float>(all < 3.0 * step ? all : 3.0 * step);
		left = 0;  // more than three steps is thrown away here: the game slows down instead
	}
	void Step()
	{
		now += frame;
		while (psi < now - 1e-7) { psi += step; ++taken; }
	}
};
static double Pieces(double a_dt, bool a_new, double* a_time = nullptr, double* a_longest = nullptr)
{
	Game game;
	constexpr int frames = 6000;
	double sum = 0;
	for (int i = 0; i < frames; ++i) {
		game.Timing(a_dt);
		sum += game.frame;
		if (a_new) {
			const Portal::LongerStep longer(Portal::StepTimes{ &game.frame, &game.step });
			if (a_longest && game.step > *a_longest) *a_longest = game.step;
			game.Step();
		} else {
			game.Step();
		}
		if (game.step != 1.0f / 60.0f) Check(false, "the game's own step is back after the room");
	}
	if (a_time) *a_time = game.psi - sum;
	return static_cast<double>(game.taken) / frames;
}
int main(int argc, char** argv)
{
	for (const double ms : { 10.0, 16.6, 20.0, 25.0, 33.3, 42.4, 50.0, 56.3 }) {
		double beyond = 0, longest = 0;
		const double before = Pieces(ms / 1000, false), now = Pieces(ms / 1000, true, &beyond, &longest);
		std::printf("      a frame of %.1f ms: %.2f steps before, %.2f now, longest %.1f ms\n", ms, before, now, longest * 1000);
		Check(now <= before + 0.001, "never more steps than before");
		Check(longest <= Portal::kLongestStep + 1e-6, "never longer than the game's own long step");
		Check(beyond > -0.001 && beyond < 0.04, "the same time passes in the room");
		if (ms >= 25.0) Check(now < before * 0.81, "a slow frame costs at least a fifth less");
	}
	Check(Pieces(0.0563, false) > 2.9 && Pieces(0.0563, true) < 2.1, "report 1369: three steps before, two now");
	{
		float frame = 0.0424f, step = 1.0f / 60.0f;
		Check(Portal::RoomStep(0.0f, step) == step && Portal::RoomStep(frame, 0.0f) == 0.0f && Portal::RoomStep(1.0f, step) == step, "nothing sensible to read: the game's length stays");
		Check(Portal::RoomStep(0.0424f, 1.0f / 30.0f) == 1.0f / 30.0f, "a big fight: already the long step");
		Check(Portal::RoomStep(0.004f, 1.0f / 240.0f) == 1.0f / 240.0f, "a fast PC: nothing changes");
		{ const Portal::LongerStep none(std::nullopt); Check(none.Small() == 0.0f, "numbers not found: nothing is touched"); }
	}
	if (argc > 1) {
		std::FILE* file = nullptr;
		if (fopen_s(&file, argv[1], "rb") || !file) { Check(false, "the game's file opens"); return 1; }
		IMAGE_DOS_HEADER dos{};
		std::fread(&dos, sizeof(dos), 1, file);
		std::fseek(file, dos.e_lfanew, SEEK_SET);
		IMAGE_NT_HEADERS64 nt{};
		std::fread(&nt, sizeof(nt), 1, file);
		IMAGE_SECTION_HEADER text{};
		std::fread(&text, sizeof(text), 1, file);
		constexpr DWORD function = 0x104AC30, frameTime = 0x20D1748;  // ID 77851 and ID 389089 in 1.7.104
		std::vector<std::uint8_t> code(0x200);
		std::fseek(file, static_cast<long>(function - text.VirtualAddress + text.PointerToRawData), SEEK_SET);
		std::fread(code.data(), 1, code.size(), file);
		std::fclose(file);
		const auto found = Portal::FindStepTimes(code.data());
		Check(found && reinterpret_cast<std::uint8_t*>(found->frame) - code.data() == static_cast<std::ptrdiff_t>(frameTime - function), "1.7.104: the frame's time is found in the real code");
		Check(found && reinterpret_cast<std::uint8_t*>(found->step) - reinterpret_cast<std::uint8_t*>(found->frame) == 8, "1.7.104: and the small step behind it");
		code[0xC6 + 3] = 0x0D;
		Check(!Portal::FindStepTimes(code.data()), "other code there: nothing is taken");
	}
	{
		Portal::WindowCost cost;
		std::string line;
		for (double t = 1; t < 70; t += 0.042) {
			cost.Stepped(0x16A10, 1.5, 2);
			cost.Stepped(0x37EE9, 3.0, 2);
			if (auto s = cost.Frame(t, 2, 2, 4.5); !s.empty()) line = s;
		}
		std::printf("      %s\n", line.c_str());
		Check(line.find("physics by place: 00037EE9 3.00 ms in 2.0 small steps") != std::string::npos, "the log names the dearest place first");
	}
	return failed != 0;
}
