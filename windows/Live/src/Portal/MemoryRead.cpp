// SPDX-License-Identifier: GPL-3.0-or-later
#include "Portal/MemoryRead.h"

#include <Windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

namespace
{
	constexpr float Gigabytes(std::uint64_t a_bytes) { return static_cast<float>(static_cast<double>(a_bytes) / (1024. * 1024. * 1024.)); }

	// How much larger Windows may still make its page file. Its limit moves with
	// the file, so "what is left" alone reads far too low on a PC where Windows
	// sizes the file itself. Nothing readable: no growth.
	float PageFileGrowth(float a_ram, float a_current)
	{
		wchar_t text[1024]{};
		DWORD   size = sizeof(text);
		if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management", L"PagingFiles",
				RRF_RT_REG_MULTI_SZ, nullptr, text, &size) != ERROR_SUCCESS) return 0.f;
		float most = 0.f;
		int   files = 0;
		for (const wchar_t* line = text; *line; line += std::wcslen(line) + 1) {
			const auto setting = Portal::ReadPageFile(line);
			wchar_t    drive[4]{ setting.drive, L':', L'\\', 0 };
			if (!setting.drive) {
				wchar_t windows[MAX_PATH]{};
				if (!GetWindowsDirectoryW(windows, MAX_PATH)) return 0.f;
				drive[0] = windows[0];
			}
			ULARGE_INTEGER whole{}, free{};
			if (!GetDiskFreeSpaceExW(drive, nullptr, &whole, &free)) return 0.f;
			// With several files their present sizes aren't told apart here: the whole
			// counts for the first, so the growth comes out too low, never too high.
			most += Portal::LargestPageFile(setting.most, a_ram, Gigabytes(whole.QuadPart), Gigabytes(free.QuadPart), files++ ? 0.f : a_current);
		}
		return std::max(0.f, most - a_current);
	}

	IDXGIAdapter3* Card()
	{
		using Microsoft::WRL::ComPtr;
		// Kept to the end of the process: let go while the DLL unloads, the
		// renderer it belongs to is already gone.
		static IDXGIAdapter3* const card = [] {
			IDXGIAdapter3* found = nullptr;
			auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
			auto* context = renderer ? reinterpret_cast<ID3D11DeviceContext*>(renderer->GetRuntimeData().context) : nullptr;
			if (!context) return found;
			ComPtr<ID3D11Device> device;
			ComPtr<IDXGIDevice>  dxgi;
			ComPtr<IDXGIAdapter> adapter;
			context->GetDevice(device.GetAddressOf());
			if (device && SUCCEEDED(device.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(adapter.GetAddressOf()))) {
				if (FAILED(adapter->QueryInterface(IID_PPV_ARGS(&found)))) found = nullptr;
			}
			return found;
		}();
		return card;
	}
}

Portal::MemoryReading Portal::ReadMemory()
{
	MemoryReading  out;
	MEMORYSTATUSEX status{ sizeof(status) };
	if (GlobalMemoryStatusEx(&status)) {
		const float ram = Gigabytes(status.ullTotalPhys);
		const float limit = Gigabytes(status.ullTotalPageFile);
		out.left = Gigabytes(status.ullAvailPageFile) + PageFileGrowth(ram, std::max(0.f, limit - ram));
	}
	DXGI_QUERY_VIDEO_MEMORY_INFO video{};
	if (auto* card = Card(); card && SUCCEEDED(card->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &video))) {
		out.cardUsed = Gigabytes(video.CurrentUsage);
		out.cardBudget = Gigabytes(video.Budget);
	}
	return out;
}
