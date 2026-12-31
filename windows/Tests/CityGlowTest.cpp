// SPDX-License-Identifier: GPL-3.0-or-later
// F3708. Desk test of CityGlow.h, no game. From an x64 Visual Studio prompt in windows:
//   cl /nologo /std:c++latest /EHsc /utf-8 /W4 /I Live/src Tests/CityGlowTest.cpp && CityGlowTest.exe
#include <cstdio>
#include "Portal/CityGlow.h"
using namespace Portal::CityGlow;
static int failed = 0;
static void Check(bool a_ok, const char* a_what) { std::printf("%s  %s\n", a_ok ? "ok  " : "FAIL", a_what); if (!a_ok) ++failed; }
int main()
{
	Check(IsSwitch(0x000B11EC) && IsSwitch(0x000CD66A), "both switches are heard");
	Check(!IsSwitch(0x0009C8D4) && !IsSwitch(0) && !IsSwitch(0x00000014), "nothing else is");
	State s{ true, true, true, false, true, 0x0001A27A, kCity };
	Check(Wrong(s), "report 1409: the glow is on and the player is in the streets");
	Check(Describe(s) == "glow on, drawn; script on the street's switch no, on the palace's yes; player in 0001A27A, world 0001A26F", "the line names each step");
	s.on = false; Check(!Wrong(s), "off in the streets: right");
	s.on = true; s.world = 0x3C; Check(!Wrong(s), "on outside the walls: right");
	s.world = 0; Check(!Wrong(s), "on with the player indoors: nothing is said");
	Check(!Wrong(State{}) && Describe(State{}) == "the glow isn't in this game", "no glow in the game: nothing is said");
	std::printf(failed ? "FAILED %d\n" : "ALL PASS\n", failed);
	return failed;
}
