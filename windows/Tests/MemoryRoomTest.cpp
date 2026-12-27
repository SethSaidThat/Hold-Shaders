// SPDX-License-Identifier: GPL-3.0-or-later
// Memory rules of Hold Windows (card F3272). From an x64 Visual Studio prompt, in windows/:
//   cl /nologo /std:c++latest /EHsc /utf-8 /W4 /I Live/src Tests/MemoryRoomTest.cpp /link d3d11.lib dxgi.lib advapi32.lib
#include <Windows.h>
#include <d3d11.h>
#include <cstdio>
#include <cstdint>
#include "Portal/CellCleanup.h"

// Only what MemoryRead.cpp asks of the game: the device context it draws with.
namespace RE::BSGraphics
{
	struct Renderer
	{
		struct Data { ID3D11DeviceContext* context = nullptr; } data;
		static Renderer* GetSingleton() { static Renderer one; return &one; }
		Data& GetRuntimeData() { return data; }
	};
}
#include "../Live/src/Portal/MemoryRead.cpp"

static int bad = 0;
static void Check(bool a_ok, const char* a_what) { std::printf("%s  %s\n", a_ok ? "ok  " : "FAIL", a_what); bad += !a_ok; }

int main()
{
	using Portal::MemoryRoom, Portal::MemoryReading;
	{
		MemoryRoom room;
		Check(room.Street(9) && room.AnotherRoom() && room.Rooms(4) == 4 && !room.LetOneGo(4, 4) && !room.Tidy(), "nothing readable: everything as before");
		room.Read({ 40.f, 5.f, 10.f });
		Check(room.Street(9) && room.AnotherRoom() && !room.LetOneGo(4, 4), "plenty left: street and four rooms, none let go");
	}
	{
		// 25 Dec 18:11-18:18 (F2883): 2.5 GB left, four rooms at most. The old rule only counted rooms.
		float left = 2.5f; int held = 4; bool again = false;
		MemoryRoom room;
		for (int i = 0; i < 20; ++i) {
			room.Read({ left, 7.5f, 9.9f });
			if (room.LetOneGo(held, 4)) { --held; left += .7f; }
			else if (held < room.Rooms(4) && room.AnotherRoom()) { ++held; left -= .7f; again = true; }
		}
		std::printf("      25 Dec: old rule keeps 4 rooms at 2.5 GB; new: %d rooms, %.1f GB left\n", held, left);
		Check(held < 4 && left >= MemoryRoom::kLow && !again, "25 Dec: rooms go until 4 GB are left, none comes back at once");
		room.Read({ 2.5f, 7.5f, 9.9f });
		Check(!room.Street(9) && !room.AnotherRoom() && room.Tidy(), "25 Dec: no street, no other room, released rooms are unloaded");
	}
	{
		// 27 Dec (F3272), from HOLDLOG: 13.7 GB before the street, 8.1 outside, then four rooms of 0.7.
		MemoryRoom room;
		room.Read({ 13.7f, 7.8f, 9.9f });
		Check(room.Street(9), "27 Dec in the inn: enough for the street, the windows stay live");
		room.Read({ 8.1f, 7.8f, 9.9f });
		Check(room.Street(0) && room.Street(3), "27 Dec back into the inn: the street is still loaded, the windows are live again");
		Check(!room.Street(9), "27 Dec into another town's inn: that street doesn't fit");
		room.Read({ 3.9f, 7.8f, 9.9f });
		Check(!room.Street(0), "almost nothing left: not even a loaded street");
		room.Read({ 5.5f, 7.8f, 9.9f });
		Check(!room.AnotherRoom() && room.OtherRoom() && !room.LetOneGo(2, 4), "between 5 and 7 GB: no extra room, a nearer one may take a farther one's place");
		float left = 8.1f; int held = 0, turns = 0;
		for (int i = 0; i < 40; ++i) {
			room.Read({ left, 7.4f, 11.2f });
			if (room.LetOneGo(held, 4)) { --held; left += .7f; ++turns; }
			else if (held < room.Rooms(4) && room.AnotherRoom()) { ++held; left -= .7f; }
		}
		std::printf("      27 Dec outside: old rule 4 rooms, %.1f GB left; new: %d rooms, %.1f GB left\n", 8.1f - 4 * .7f, held, left);
		Check(held >= 1 && held < 4 && left > 6.f && turns == 0, "27 Dec outside: the nearest rooms load, it stops before 6 GB, no to and fro");
		room.Read({ 8.7f, 11.4f, 9.85f });
		Check(room.CardFull() && room.Rooms(4) == 2 && room.LetOneGo(4, 4) && room.LetOneGo(3, 4) && !room.LetOneGo(2, 4), "a full card keeps the two nearest rooms");
		room.Read({ 8.7f, 9.0f, 9.85f });
		Check(room.CardFull(), "just under full: no change of mind");
		room.Read({ 8.7f, 8.0f, 9.85f });
		Check(!room.CardFull() && room.Rooms(4) == 4 && room.Rooms(1) == 1, "well under full: as set again");
	}
	{
		const auto a = Portal::ReadPageFile(L"?:\\pagefile.sys"), b = Portal::ReadPageFile(L"c:\\pagefile.sys 0 0"), c = Portal::ReadPageFile(L"D:\\pagefile.sys 16384 40960 "), d = Portal::ReadPageFile(L"");
		Check(!a.drive && a.most == 0.f && b.drive == L'C' && b.most == 0.f && c.drive == L'D' && c.most == 40.f && !d.drive && d.most == 0.f, "Windows' page file lines are read");
		Check(Portal::LargestPageFile(0.f, 16.f, 1000.f, 200.f, 4.f) == 48.f, "sized by Windows, 16 GB of RAM: up to 48 GB");
		Check(Portal::LargestPageFile(0.f, 32.f, 256.f, 200.f, 4.f) == 32.f, "sized by Windows: an eighth of the drive at most");
		Check(Portal::LargestPageFile(0.f, 32.f, 1000.f, 6.f, 4.f) == 9.f, "a nearly full drive: only what it can still hold");
		Check(Portal::LargestPageFile(40.f, 32.f, 1900.f, 275.f, 40.f) == 40.f, "a fixed size: no growth");
	}
	{
		int  cells[5]{};
		int* buffer[3]{ &cells[0], &cells[1], &cells[2] };
		Check(Portal::CellCleanup::TakeOut(std::span<int*>{ buffer }, static_cast<const int*>(&cells[1])) && buffer[0] == &cells[0] && buffer[1] == &cells[2] && !buffer[2], "a room out of the middle: the older one moves up");
		Check(!Portal::CellCleanup::TakeOut(std::span<int*>{ buffer }, static_cast<const int*>(&cells[4])) && buffer[1] == &cells[2], "a room that isn't there: nothing moves");
		Check(!Portal::CellCleanup::TakeOut(std::span<int*>{ buffer }, static_cast<const int*>(nullptr)), "no room: nothing");
		Check(Portal::CellCleanup::TakeOut(std::span<int*>{ buffer }, static_cast<const int*>(&cells[2])) && !buffer[1] && !Portal::CellCleanup::TakeOut(std::span<int*>{ buffer }, static_cast<const int*>(&cells[2])), "taken out once, never twice");
		Check(!Portal::CellCleanup::TakeOut(std::span<int*>{}, static_cast<const int*>(&cells[2])), "an empty buffer");
	}
	{
		ID3D11Device* device = nullptr;
		auto& context = RE::BSGraphics::Renderer::GetSingleton()->data.context;
		const auto made = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context);
		const auto now = Portal::ReadMemory();
		MEMORYSTATUSEX status{ sizeof(status) }; GlobalMemoryStatusEx(&status);
		std::printf("      this PC now: %.1f GB left (Windows says %.1f), card %.2f of %.1f GB\n", now.left, status.ullAvailPageFile / 1073741824., now.cardUsed, now.cardBudget);
		Check(std::abs(now.left - status.ullAvailPageFile / 1073741824.) < 1., "this PC: a fixed page file, no growth counted");
		Check(FAILED(made) || now.cardBudget > 1.f, "this PC: the card is read");
	}
	std::printf(bad ? "%d FAILED\n" : "ALL PASS\n", bad);
	return bad;
}
