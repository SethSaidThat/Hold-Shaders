// Windows NG gameplay hooks, adapted from Seamless Skyrim (GPL-3.0-or-later).
#include "Hooks.h"
#include "FrameHooks.h"
#include "Portal/CameraLimit.h"
#include "Portal/StreetReload.h"
#include "Portal/WeatherSounds.h"
#include "Portal/PortalManager.h"
#include "Portal/Travel.h"
#include "Portal/DoorwaySnapshot.h"
#include "Portal/DoorwayExposure.h"

#include <commctrl.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

namespace
{
    // The game thread also owns the render window. Skyrim can queue a resize
    // during WM_WINDOWPOSCHANGED, set quitGame in WM_DESTROY, then still run
    // Renderer::Begin once more. That resize would recreate buffers for a
    // destroyed HWND. Keep all normal close and resize handling intact.
    HWND gameWindow{};

    LRESULT CALLBACK OnGameWindow(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
    {
        if (message == WM_NCDESTROY) {
            RemoveWindowSubclass(window, OnGameWindow, id);
            gameWindow = nullptr;
            auto* main = RE::Main::GetSingleton();
            if (main && main->GetRuntimeData().quitGame && reinterpret_cast<HWND>(main->wnd) == window) {
                auto* data = RE::BSGraphics::Renderer::GetRendererDataSingleton();
                if (data && data->requestedWindowSizeChange) {
                    data->requestedWindowSizeChange = false;
                    logger::info("frame hooks: discarded pending resize of the closing game window");
                }
            }
        }
        return DefSubclassProc(window, message, wp, lp);
    }

    void WatchGameWindow()
    {
        auto* main = RE::Main::GetSingleton();
        const auto* target = RE::BSGraphics::Renderer::GetCurrentRenderWindow();
        if (!main || !target || main->GetRuntimeData().quitGame || gameWindow) return;
        const auto window = reinterpret_cast<HWND>(target->hWnd);
        if (!window || window != reinterpret_cast<HWND>(main->wnd) ||
            GetWindowThreadProcessId(window, nullptr) != GetCurrentThreadId()) return;
        if (SetWindowSubclass(window, OnGameWindow, reinterpret_cast<UINT_PTR>(OnGameWindow), 0)) {
            gameWindow = window;
        } else {
            logger::warn("frame hooks: unable to monitor game window shutdown");
        }
    }

    struct PlayerUpdateHook
    {
        static void Thunk(RE::PlayerCharacter* a_this, float a_delta)
        {
            func(a_this, a_delta);
            // A display change can replace the original window.
            if (!gameWindow) {
                static unsigned retry = 0;
                if ((retry++ & 127u) == 0) WatchGameWindow();
            }
            if (FrameHooks::loadingSave.load()) return;
            Portal::StreetReload::Update();
            Portal::Manager::Update(a_delta);
        }
        static inline REL::Relocation<decltype(Thunk)> func;
    };

}

namespace FrameHooks
{
	void Install()
	{
		if (!Portal::Manager::HooksInstalled()) {
			logger::info("frame hooks: none needed");
			return;
		}
		REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE_PlayerCharacter[0] };
		Hooks::VFunc(vtable, 0xAD, PlayerUpdateHook::Thunk, PlayerUpdateHook::func);
		// kDataLoaded can run on the loader thread.
		SKSE::GetTaskInterface()->AddTask(WatchGameWindow);
		logger::info("Windows NG: player update installed");
	}

	void BeginShutdown()
	{
		if (gameWindow) {
			RemoveWindowSubclass(gameWindow, OnGameWindow, reinterpret_cast<UINT_PTR>(OnGameWindow));
			gameWindow = nullptr;
		}
	}

	void MarkArrivalFrame()
	{
	}
}
