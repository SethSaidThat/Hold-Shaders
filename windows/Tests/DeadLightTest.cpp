// SPDX-License-Identifier: GPL-3.0-or-later
// F3670 and F3726, desk test, no game: the log's own parts. cl /std:c++latest /EHsc DeadLightTest.cpp
#include "../Live/src/Portal/DeadLight.h"
#include "../Live/src/Portal/LookedAt.h"
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
using namespace Portal;
int bad = 0;
void Check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
struct Light { std::uint64_t table = 0x7FF712345678; std::uint32_t count = 1; char rest[0x134]{}; };
int main()
{
	// What the game does at ID 106341: it counts the light and puts it in the list.
	const auto queue = [](Light& l) { ++l.count; };
	Light dead; dead.table = 0x1F0000B0A40; dead.count = 0;  // as report 1437 shows it: the heap's link, nobody's
	const auto before = DeadLight::Freed(DeadLight::Look(&dead));
	queue(dead);
	const auto after = DeadLight::Freed(DeadLight::Look(&dead));
	Check(before, "a freed light is seen before the game counts it");
	Check(!after, "afterwards it looks alive: the look before the update can't see it, so the log needs the other place too");
	Light alive; Check(!DeadLight::Freed(DeadLight::Look(&alive)), "a live light is never called dead");
	auto* page = VirtualAlloc(nullptr, 4096, MEM_RESERVE, PAGE_NOACCESS);
	Check(DeadLight::Freed(DeadLight::Look(page)), "memory that is gone is reported, not a crash");

	DeadLight::Taken taken;
	Check(taken.Before(&alive).starts_with("never"), "unknown light");
	taken.Add(&alive, "first"); taken.Add(&dead, "other"); taken.Add(&alive, "second");
	Check(taken.Before(&alive).starts_with("second, "), "the same address twice: the newest is told");
	for (int i = 0; i < 300; ++i) taken.Add(reinterpret_cast<void*>(std::uintptr_t(0x1000 + i)), "x");
	Check(taken.Before(&alive).starts_with("never") && taken.Before(reinterpret_cast<void*>(std::uintptr_t(0x1000 + 299))).starts_with("x"), "old entries go, new ones stay");
	std::vector<std::thread> threads;
	for (int t = 0; t < 8; ++t) threads.emplace_back([&] { for (int i = 0; i < 20000; ++i) { taken.Add(&dead, "thread"); taken.Before(&dead); } });
	for (auto& t : threads) t.join();
	Check(taken.Before(&dead).starts_with("thread"), "eight threads at once");

	DeadLight::OncePerSecond line; const auto t0 = std::chrono::steady_clock::now(); int lines = 0;
	for (int i = 0; i < 7200; ++i) lines += line(0x1A689, t0 + std::chrono::milliseconds(467 * i));  // report 1437: every 0.467 s, an hour
	Check(lines > 2300 && lines < 3400, "one person's light: about a line a second, still there after an hour");
	for (std::uint32_t i = 0; i < 500; ++i) line(i, t0);
	Check(line(0x99999, t0 + std::chrono::hours(2)), "many people: a new one is still written");

	Check(!std::strcmp(LookedAt::Why({900, 5, true, true, false}), "its view is drawn"), "drawn");
	Check(std::strstr(LookedAt::Why({2700, 5, true, false, false}), "too far"), "past 2600 units");
	Check(std::strstr(LookedAt::Why({2100, 5, false, false, false}), "isn't loaded"), "within 2600, not loaded (door past 2000)");
	Check(std::strstr(LookedAt::Why({500, -5, true, false, false}), "behind"), "from behind");
	Check(std::strstr(LookedAt::Why({500, 5, true, false, true}), "more windows"), "over the limit");
	Check(std::strstr(LookedAt::Why({500, 5, true, false, false}), "moved or changed"), "loaded, near and still not drawn");
	std::printf(bad ? "%d FAILED\n" : "ALL PASS\n", bad);
	return bad;
}
