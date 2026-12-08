#include "HDRDisplay.h"

#include "PCH.h"

#include "Buffer.h"
#include "CameraFX.h"
#include "Effects11.h"
#include "Globals.h"
#include "I18n/I18n.h"
#include "LinearLighting.h"
#include "Menu.h"
#include "PostProcessing.h"
#include "ScreenshotFeature.h"
#include "ShaderCache.h"
#include "State.h"
#include "Upscaling.h"
#include "Util.h"
#include <algorithm>
#include <dxgi1_4.h>
#include <dxgi1_6.h>
#include <imgui.h>

#define I18N_KEY_PREFIX "feature.hdr_display."

// Win11 24H2 display config types. Compat_ prefix avoids collision with SDK enum members.
typedef enum
{
	Compat_DISPLAYCONFIG_ADVANCED_COLOR_MODE_SDR = 0,
	Compat_DISPLAYCONFIG_ADVANCED_COLOR_MODE_WCG = 1,
	Compat_DISPLAYCONFIG_ADVANCED_COLOR_MODE_HDR = 2
} Compat_DISPLAYCONFIG_ADVANCED_COLOR_MODE;

typedef struct Compat_DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2
{
	DISPLAYCONFIG_DEVICE_INFO_HEADER header;
	union
	{
		struct
		{
			UINT32 advancedColorSupported: 1;
			UINT32 advancedColorActive: 1;
			UINT32 reserved1: 1;
			UINT32 advancedColorLimitedByPolicy: 1;
			UINT32 highDynamicRangeSupported: 1;
			UINT32 highDynamicRangeUserEnabled: 1;
			UINT32 wideColorSupported: 1;
			UINT32 wideColorUserEnabled: 1;
			UINT32 reserved: 24;
		};
		UINT32 value;
	};
	DISPLAYCONFIG_COLOR_ENCODING colorEncoding;
	UINT32 bitsPerColorChannel;
	Compat_DISPLAYCONFIG_ADVANCED_COLOR_MODE activeColorMode;
} Compat_DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2;

static constexpr DISPLAYCONFIG_DEVICE_INFO_TYPE kDisplayConfigGetAdvancedColorInfo2 =
	static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(15);

// HDR display detection
// Credits: Luma Framework by Filippo Tarpini (MIT License)
// https://github.com/Filoppi/Luma-Framework/blob/f1fbc2a36f2d24fd551721ce90f26821a8e754c1/Source/Core/utils/display.hpp
namespace
{
	// Returns the GDI device name for the swap chain's output via GetContainingOutput.
	// Returns false if the output cannot be determined (e.g. Streamline wraps the swap chain).
	bool GetSwapChainOutputDeviceName(IDXGISwapChain* swapChain, WCHAR (&outDeviceName)[32])
	{
		winrt::com_ptr<IDXGIOutput> output;
		if (FAILED(swapChain->GetContainingOutput(output.put())))
			return false;
		DXGI_OUTPUT_DESC desc{};
		if (FAILED(output->GetDesc(&desc)))
			return false;
		wcsncpy_s(outDeviceName, desc.DeviceName, _TRUNCATE);
		// DeviceName is ASCII (e.g. "\\.\DISPLAY1") — safe to log as narrow string
		char narrowName[32]{};
		WideCharToMultiByte(CP_UTF8, 0, desc.DeviceName, -1, narrowName, sizeof(narrowName), nullptr, nullptr);
		logger::debug("[HDR] Swap chain output device: {}", narrowName);
		return true;
	}

	bool GetDisplayConfigPathInfo(IDXGISwapChain* swapChain, DISPLAYCONFIG_PATH_INFO& outPathInfo)
	{
		WCHAR deviceName[32]{};
		if (!GetSwapChainOutputDeviceName(swapChain, deviceName))
			return false;

		uint32_t pathCount, modeCount;
		if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS)
			return false;

		std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
		std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
		if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS)
			return false;

		for (auto& pathInfo : paths) {
			// DISPLAYCONFIG_SOURCE_IN_USE skips inactive sources (disconnected displays)
			if (!(pathInfo.flags & DISPLAYCONFIG_PATH_ACTIVE) ||
				!(pathInfo.sourceInfo.statusFlags & DISPLAYCONFIG_SOURCE_IN_USE))
				continue;

			// QDC_ONLY_ACTIVE_PATHS excludes virtual-mode paths; no index selection needed
			DISPLAYCONFIG_SOURCE_DEVICE_NAME sourceName{};
			sourceName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
			sourceName.header.size = sizeof(sourceName);
			sourceName.header.adapterId = pathInfo.sourceInfo.adapterId;
			sourceName.header.id = pathInfo.sourceInfo.id;
			if (DisplayConfigGetDeviceInfo(&sourceName.header) == ERROR_SUCCESS) {
				if (wcscmp(sourceName.viewGdiDeviceName, deviceName) == 0) {
					outPathInfo = pathInfo;
					return true;
				}
			}
		}
		return false;
	}

	bool IsHDRSupportedAndEnabled(IDXGISwapChain* swapChain, bool& supported, bool& enabled)
	{
		supported = false;
		enabled = false;

		DISPLAYCONFIG_PATH_INFO pathInfo{};
		if (!GetDisplayConfigPathInfo(swapChain, pathInfo)) {
			// GetContainingOutput fails under frame-gen wrappers. Fall back to enumerating
			// the device adapter's outputs by HMONITOR. Only detects active HDR, not capable.
			HWND outputWindow = nullptr;
			DXGI_SWAP_CHAIN_DESC scDescFull{};
			if (SUCCEEDED(swapChain->GetDesc(&scDescFull)))
				outputWindow = scDescFull.OutputWindow;

			HMONITOR hMonitor = outputWindow ? MonitorFromWindow(outputWindow, MONITOR_DEFAULTTONEAREST) : nullptr;
			if (!hMonitor) {
				logger::warn("[HDR] HDR detection failed - cannot determine monitor from swap chain OutputWindow");
				return false;
			}

			// Enumerate outputs on the device's own adapter; avoids touching other GPUs.
			winrt::com_ptr<IDXGIDevice> dxgiDevice;
			winrt::com_ptr<IDXGIAdapter> adapter;
			if (globals::d3d::device &&
				SUCCEEDED(globals::d3d::device->QueryInterface(IID_PPV_ARGS(dxgiDevice.put()))) &&
				SUCCEEDED(dxgiDevice->GetAdapter(adapter.put()))) {
				for (UINT oi = 0;; ++oi) {
					winrt::com_ptr<IDXGIOutput> out;
					HRESULT hr = adapter->EnumOutputs(oi, out.put());
					if (hr == DXGI_ERROR_NOT_FOUND)
						break;
					if (FAILED(hr)) {
						logger::debug("[HDR] EnumOutputs failed: hr=0x{:08X}", static_cast<unsigned>(hr));
						break;
					}
					DXGI_OUTPUT_DESC outDesc{};
					if (FAILED(out->GetDesc(&outDesc)) || outDesc.Monitor != hMonitor)
						continue;
					winrt::com_ptr<IDXGIOutput6> out6;
					if (SUCCEEDED(out->QueryInterface(IID_PPV_ARGS(out6.put())))) {
						DXGI_OUTPUT_DESC1 desc1{};
						if (SUCCEEDED(out6->GetDesc1(&desc1))) {
							enabled = desc1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
							supported = enabled;
							logger::debug("[HDR] DXGI fallback detection: colorSpace={}", static_cast<int>(desc1.ColorSpace));
							return true;
						}
					}
				}
			}
			logger::warn("[HDR] HDR detection failed - cannot determine monitor (Streamline/frame-gen?)");
			return false;
		}

		// Try Windows 11 24H2+ API first - directly reports HDR hardware capability
		// Credits: renodx by clshortfuse (MIT License)
		// https://github.com/clshortfuse/renodx/blob/01f3739685ba8f850d82fb1a11a5ec1104e6b1b8/src/games/hollowknight-silksong/addon.cpp#L545
		Compat_DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2 colorInfo2{};
		colorInfo2.header.type = kDisplayConfigGetAdvancedColorInfo2;
		colorInfo2.header.size = sizeof(colorInfo2);
		colorInfo2.header.adapterId = pathInfo.targetInfo.adapterId;
		colorInfo2.header.id = pathInfo.targetInfo.id;
		if (DisplayConfigGetDeviceInfo(&colorInfo2.header) == ERROR_SUCCESS) {
			supported = colorInfo2.highDynamicRangeSupported != 0;
			enabled = colorInfo2.activeColorMode == Compat_DISPLAYCONFIG_ADVANCED_COLOR_MODE_HDR;
			UINT32 hdrSupported = colorInfo2.highDynamicRangeSupported;
			UINT32 activeMode = static_cast<UINT32>(colorInfo2.activeColorMode);
			logger::debug("[HDR] Win11 24H2 detection: highDynamicRangeSupported={}, activeColorMode={}", hdrSupported, activeMode);
			return true;
		}

		// Fallback for older Windows versions
		DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO colorInfo{};
		colorInfo.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
		colorInfo.header.size = sizeof(colorInfo);
		colorInfo.header.adapterId = pathInfo.targetInfo.adapterId;
		colorInfo.header.id = pathInfo.targetInfo.id;
		if (DisplayConfigGetDeviceInfo(&colorInfo.header) == ERROR_SUCCESS) {
			supported = colorInfo.advancedColorSupported != 0;

			DXGI_COLOR_SPACE_TYPE swapChainOutputColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
			{
				winrt::com_ptr<IDXGIOutput> containingOutput;
				if (SUCCEEDED(swapChain->GetContainingOutput(containingOutput.put()))) {
					winrt::com_ptr<IDXGIOutput6> out6;
					if (SUCCEEDED(containingOutput->QueryInterface(IID_PPV_ARGS(out6.put())))) {
						DXGI_OUTPUT_DESC1 desc1{};
						if (SUCCEEDED(out6->GetDesc1(&desc1)))
							swapChainOutputColorSpace = desc1.ColorSpace;
					}
				}
			}

			enabled = (colorInfo.advancedColorEnabled != 0) && (swapChainOutputColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
			UINT32 advancedSupported = colorInfo.advancedColorSupported;
			UINT32 advancedEnabled = colorInfo.advancedColorEnabled;
			int colorSpaceInt = static_cast<int>(swapChainOutputColorSpace);
			logger::debug("[HDR] Legacy detection: advancedColorSupported={}, advancedColorEnabled={}, swapChainColorSpace={}, enabled={}",
				advancedSupported, advancedEnabled, colorSpaceInt, enabled);
			return true;
		}

		return false;
	}

	// Hook structs for the HDR pipeline - installed in PostPostLoad when Upscaling is not loaded.
	// When Upscaling IS loaded, it installs equivalent hooks covering the same addresses.
	struct HDR_Main_PostProcessing
	{
		static void thunk(RE::ImageSpaceManager* a_this, uint32_t a3, RE::RENDER_TARGET a_target, void* a_4, bool a_5)
		{
			auto* hdr = &globals::features::hdrDisplay;
			hdr->RedirectFramebuffer();
			func(a_this, a3, a_target, a_4, a_5);
			hdr->RestoreFramebuffer();
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	struct HDR_MenuManagerDrawInterfaceStartHook
	{
		static void thunk(int64_t a1)
		{
			globals::features::screenshotFeature.SnapshotCleanScene();
			globals::features::hdrDisplay.EnsureComposeBeforeOverlays();      // hold.13 (report 349)
			globals::features::hdrDisplay.SetUIBuffer();
			globals::features::cameraFX.DrawBeforeInterface();
			func(a1);
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	// Bink movies draw into kFRAMEBUFFER outside both redirects, so ApplyHDR would overwrite them.
	// Route the draw into the UI buffer like the interface; the Present path undoes it.
	struct HDR_Movie_Draw
	{
		static void thunk(void* a_movie)
		{
			auto& hdr = globals::features::hdrDisplay;
			if (hdr.settings.enableHDR && !hdr.framebufferRedirected && hdr.hdrTexture && hdr.hdrTexture->rtv) {
				const float clearColor[4]{};
				globals::d3d::context->ClearRenderTargetView(hdr.hdrTexture->rtv.get(), clearColor);
				hdr.movieDrawnFrame = globals::state->frameCount;
				hdr.SetUIBuffer();
			}

			func(a_movie);
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};
}

namespace
{
	const char* GetSwapChainFormatName(DXGI_FORMAT a_format)
	{
		switch (a_format) {
		case DXGI_FORMAT_R10G10B10A2_UNORM:
			return "R10G10B10A2_UNORM (HDR10)";
		case DXGI_FORMAT_R16G16B16A16_FLOAT:
			return "R16G16B16A16_FLOAT (scRGB)";
		case DXGI_FORMAT_R8G8B8A8_UNORM:
			return "R8G8B8A8_UNORM (SDR 8-bit)";
		case DXGI_FORMAT_B8G8R8A8_UNORM:
			return "B8G8R8A8_UNORM (SDR 8-bit)";
		default:
			return "other";
		}
	}

	DXGI_FORMAT GetPresentSwapChainFormat()
	{
		auto& upscaling = globals::features::upscaling;
		if (upscaling.d3d12SwapChainActive)
			return upscaling.dx12SwapChain.swapChainDesc.Format;
		DXGI_SWAP_CHAIN_DESC desc{};
		if (globals::d3d::swapChain && SUCCEEDED(globals::d3d::swapChain->GetDesc(&desc)))
			return desc.BufferDesc.Format;
		return DXGI_FORMAT_UNKNOWN;
	}

	// ---- F1544 (app reports 323, 349: no UI with HDR on). LOGGING ONLY: these helpers read state and write log lines. ----

	constexpr uint32_t kHDRLogChangeLineCap = 200;

	// Once-per-change lines go through here, so a state that flips every frame cannot flood HoldShaders.log.
	bool TakeHDRLogLine(uint32_t& a_count)
	{
		if (a_count < kHDRLogChangeLineCap) {
			++a_count;
			return true;
		}
		if (a_count == kHDRLogChangeLineCap) {
			++a_count;
			logger::info("[HDR log] {} change lines written; further HDR path changes are not logged this session", kHDRLogChangeLineCap);
		}
		return false;
	}

	uint32_t HDRLogFrame()
	{
		return globals::state ? static_cast<uint32_t>(globals::state->frameCount) : 0u;
	}

	const char* FormatNameForLog(DXGI_FORMAT a_format)
	{
		switch (a_format) {
		case DXGI_FORMAT_UNKNOWN:
			return "UNKNOWN";
		case DXGI_FORMAT_R10G10B10A2_UNORM:
			return "R10G10B10A2_UNORM";
		case DXGI_FORMAT_R10G10B10A2_TYPELESS:
			return "R10G10B10A2_TYPELESS";
		case DXGI_FORMAT_R16G16B16A16_FLOAT:
			return "R16G16B16A16_FLOAT";
		case DXGI_FORMAT_R16G16B16A16_TYPELESS:
			return "R16G16B16A16_TYPELESS";
		case DXGI_FORMAT_R11G11B10_FLOAT:
			return "R11G11B10_FLOAT";
		case DXGI_FORMAT_R8G8B8A8_UNORM:
			return "R8G8B8A8_UNORM";
		case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
			return "R8G8B8A8_UNORM_SRGB";
		case DXGI_FORMAT_R8G8B8A8_TYPELESS:
			return "R8G8B8A8_TYPELESS";
		case DXGI_FORMAT_B8G8R8A8_UNORM:
			return "B8G8R8A8_UNORM";
		case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
			return "B8G8R8A8_UNORM_SRGB";
		case DXGI_FORMAT_B8G8R8A8_TYPELESS:
			return "B8G8R8A8_TYPELESS";
		default:
			return "other";
		}
	}

	const char* ColorSpaceNameForLog(int a_colorSpace)
	{
		switch (a_colorSpace) {
		case -1:
			return "none asked yet";
		case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709:
			return "RGB_FULL_G22_NONE_P709 (sRGB SDR)";
		case DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709:
			return "RGB_FULL_G10_NONE_P709 (scRGB)";
		case DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:
			return "RGB_FULL_G2084_NONE_P2020 (HDR10 PQ)";
		case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020:
			return "RGB_FULL_G22_NONE_P2020";
		default:
			return "other";
		}
	}

	std::string ResourceFormatForLog(ID3D11Resource* a_resource)
	{
		if (!a_resource)
			return "none";
		winrt::com_ptr<ID3D11Texture2D> texture;
		const HRESULT hr = a_resource->QueryInterface(IID_PPV_ARGS(texture.put()));
		if (FAILED(hr) || !texture)
			return std::format("not a 2D texture (hr=0x{:08X})", static_cast<uint32_t>(hr));
		D3D11_TEXTURE2D_DESC desc{};
		texture->GetDesc(&desc);
		return std::format("{} ({}) {}x{} bind=0x{:X}", static_cast<int>(desc.Format), FormatNameForLog(desc.Format), desc.Width, desc.Height, desc.BindFlags);
	}

	std::string RTVFormatForLog(ID3D11RenderTargetView* a_rtv)
	{
		if (!a_rtv)
			return "no render target view";
		D3D11_RENDER_TARGET_VIEW_DESC viewDesc{};
		a_rtv->GetDesc(&viewDesc);
		winrt::com_ptr<ID3D11Resource> resource;
		a_rtv->GetResource(resource.put());
		return std::format("view {} ({}), texture {}", static_cast<int>(viewDesc.Format), FormatNameForLog(viewDesc.Format), ResourceFormatForLog(resource.get()));
	}

	// One swap chain: GetDesc1, CheckColorSpaceSupport for the three colour spaces HDR/SDR use, and its output's DXGI_OUTPUT_DESC1.
	void LogOneSwapChainForHDR(IDXGISwapChain* a_chain, const char* a_label)
	{
		if (!a_chain) {
			logger::info("[HDR log]   {}: none", a_label);
			return;
		}

		winrt::com_ptr<IDXGISwapChain1> chain1;
		HRESULT hr = a_chain->QueryInterface(IID_PPV_ARGS(chain1.put()));
		if (SUCCEEDED(hr) && chain1) {
			DXGI_SWAP_CHAIN_DESC1 desc1{};
			hr = chain1->GetDesc1(&desc1);
			if (SUCCEEDED(hr)) {
				logger::info("[HDR log]   {}: GetDesc1 {}x{} format {} ({}), buffers {}, swap effect {}, flags 0x{:X}, alpha mode {}, scaling {}",
					a_label, desc1.Width, desc1.Height, static_cast<int>(desc1.Format), FormatNameForLog(desc1.Format), desc1.BufferCount,
					static_cast<int>(desc1.SwapEffect), desc1.Flags, static_cast<int>(desc1.AlphaMode), static_cast<int>(desc1.Scaling));
			} else {
				logger::warn("[HDR log]   {}: GetDesc1 failed hr=0x{:08X}", a_label, static_cast<uint32_t>(hr));
			}
		} else {
			DXGI_SWAP_CHAIN_DESC desc{};
			const HRESULT descHr = a_chain->GetDesc(&desc);
			logger::warn("[HDR log]   {}: no IDXGISwapChain1 (hr=0x{:08X}); GetDesc hr=0x{:08X} format {} ({}) windowed={}",
				a_label, static_cast<uint32_t>(hr), static_cast<uint32_t>(descHr), static_cast<int>(desc.BufferDesc.Format),
				FormatNameForLog(desc.BufferDesc.Format), desc.Windowed);
		}

		winrt::com_ptr<IDXGISwapChain3> chain3;
		hr = a_chain->QueryInterface(IID_PPV_ARGS(chain3.put()));
		if (FAILED(hr) || !chain3) {
			logger::warn("[HDR log]   {}: no IDXGISwapChain3 (hr=0x{:08X}), CheckColorSpaceSupport cannot run", a_label, static_cast<uint32_t>(hr));
		} else {
			static constexpr DXGI_COLOR_SPACE_TYPE kSpaces[] = {
				DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709,
				DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709,
				DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020,
			};
			for (const auto space : kSpaces) {
				UINT support = 0;
				const HRESULT checkHr = chain3->CheckColorSpaceSupport(space, &support);
				logger::info("[HDR log]   {}: CheckColorSpaceSupport({}) hr=0x{:08X} support=0x{:X} (present={}, overlay present={})",
					a_label, ColorSpaceNameForLog(static_cast<int>(space)), static_cast<uint32_t>(checkHr), support,
					(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) != 0,
					(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_OVERLAY_PRESENT) != 0);
			}
		}

		winrt::com_ptr<IDXGISwapChain4> chain4;
		hr = a_chain->QueryInterface(IID_PPV_ARGS(chain4.put()));
		logger::info("[HDR log]   {}: IDXGISwapChain4 (SetColorSpace1 / SetHDRMetaData) {} (hr=0x{:08X})", a_label,
			(SUCCEEDED(hr) && chain4) ? "available" : "NOT available", static_cast<uint32_t>(hr));

		winrt::com_ptr<IDXGIOutput> output;
		hr = a_chain->GetContainingOutput(output.put());
		if (FAILED(hr) || !output) {
			logger::warn("[HDR log]   {}: GetContainingOutput failed hr=0x{:08X} (frame-gen or Streamline wrappers do this)", a_label, static_cast<uint32_t>(hr));
			return;
		}
		winrt::com_ptr<IDXGIOutput6> output6;
		hr = output->QueryInterface(IID_PPV_ARGS(output6.put()));
		if (FAILED(hr) || !output6) {
			logger::warn("[HDR log]   {}: output has no IDXGIOutput6 (hr=0x{:08X}), no HDR metadata to read", a_label, static_cast<uint32_t>(hr));
			return;
		}
		DXGI_OUTPUT_DESC1 out{};
		hr = output6->GetDesc1(&out);
		if (FAILED(hr)) {
			logger::warn("[HDR log]   {}: IDXGIOutput6::GetDesc1 failed hr=0x{:08X}", a_label, static_cast<uint32_t>(hr));
			return;
		}
		char deviceName[64]{};
		WideCharToMultiByte(CP_UTF8, 0, out.DeviceName, -1, deviceName, static_cast<int>(sizeof(deviceName)), nullptr, nullptr);
		logger::info("[HDR log]   {}: output {} colour space {} ({}), {} bits per colour, luminance min {:.4f} / max {:.1f} / max full frame {:.1f} nits",
			a_label, deviceName, static_cast<int>(out.ColorSpace), ColorSpaceNameForLog(static_cast<int>(out.ColorSpace)), out.BitsPerColor,
			out.MinLuminance, out.MaxLuminance, out.MaxFullFrameLuminance);
		logger::info("[HDR log]   {}: output primaries R({:.4f},{:.4f}) G({:.4f},{:.4f}) B({:.4f},{:.4f}) white({:.4f},{:.4f})",
			a_label, out.RedPrimary[0], out.RedPrimary[1], out.GreenPrimary[0], out.GreenPrimary[1], out.BluePrimary[0], out.BluePrimary[1],
			out.WhitePoint[0], out.WhitePoint[1]);
	}
}

bool HDRDisplay::isHDRMonitor = false;
bool HDRDisplay::isHDRCapableMonitor = false;
bool HDRDisplay::wasExclusiveFullscreen = false;

void HDRDisplay::HoldHDROffWithoutHDRSwapChain()
{
	if (swapChainSupportsHDR || !settings.enableHDR)
		return;
	settings.enableHDR = false;
	hdrHeldOffBySwapChain = true;
	logger::warn("[HDR] HDR held off: the swap chain is {}, which cannot carry an HDR signal. Another mod may be creating the swap chain.",
		GetSwapChainFormatName(presentFormat));
}

bool HDRDisplay::DetectHDR()
{
	if (!globals::d3d::swapChain) {
		isHDRMonitor = false;
		isHDRCapableMonitor = false;
		return false;
	}

	bool hdrSupported = false;
	bool hdrEnabled = false;

	IsHDRSupportedAndEnabled(globals::d3d::swapChain, hdrSupported, hdrEnabled);

	isHDRMonitor = hdrEnabled;
	isHDRCapableMonitor = hdrSupported;
	logger::info("[HDR] HDR display detection: supported={}, enabled={}", hdrSupported, hdrEnabled);
	return hdrEnabled;
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
	HDRDisplay::Settings,
	enableHDR,
	hdrPaperWhite,
	hdrPeakNits,
	hdrUIBrightness,
	dontShowHDRWarning,
	hdrAutoDetected);

void HDRDisplay::DrawSettings()
{
	auto hdrWarningPopupTitle = std::format("{}##HDRDisplay", T(TKEY("warning_popup_title"), "HDR Warning"));

	if (isHDRMonitor) {
		Util::Text::Success(T(TKEY("display_detected"), "HDR Display Detected"));
	} else if (isHDRCapableMonitor) {
		Util::Text::Warning(T(TKEY("capable_display_windows_hdr_off"), "HDR Capable Display (Windows HDR is off)"));
		if (auto _tt = Util::HoverTooltipWrapper()) {
			ImGui::TextUnformatted(T(TKEY("capable_display_windows_hdr_off_tooltip_0"), "Your monitor supports HDR, but Windows HDR is currently disabled."));
			ImGui::TextUnformatted(T(TKEY("capable_display_windows_hdr_off_tooltip_1"), "Enable HDR in Windows Display Settings to allow auto-detection."));
		}
	} else {
		Util::Text::Warning(T(TKEY("sdr_display_not_detected"), "SDR Display (HDR not detected)"));
	}

	const bool isExclusiveFullscreen = globals::features::upscaling.loaded ? !globals::features::upscaling.isWindowed : wasExclusiveFullscreen;

	if (isExclusiveFullscreen) {
		ImGui::Spacing();
		Util::Text::WrappedWarning(T(TKEY("exclusive_fullscreen_warning"), "WARNING: Exclusive Fullscreen detected."));
		Util::Text::WrappedWarning(T(TKEY("exclusive_fullscreen_warning_detail"), "HDR is not compatible with Exclusive Fullscreen and may not work correctly. Switch to Borderless Windowed mode for proper HDR support."));
		ImGui::Spacing();
	}

	ImGui::Spacing();

	bool oldEnableHDR;
	bool currentEnableHDR;
	{
		std::lock_guard<std::mutex> lock(settingsMutex);
		oldEnableHDR = settings.enableHDR;
		currentEnableHDR = settings.enableHDR;
	}

	// Disable the checkbox only when no HDR monitor is detected AND HDR is not already on
	// (allow disabling HDR even on SDR if it was enabled from saved settings).
	{
		auto _ = Util::DisableGuard(!swapChainSupportsHDR || (!isHDRMonitor && !currentEnableHDR));
		if (ImGui::Checkbox(T(TKEY("enable_hdr"), "Enable HDR"), &currentEnableHDR)) {
			std::lock_guard<std::mutex> lock(settingsMutex);
			settings.enableHDR = currentEnableHDR;
			HoldHDROffWithoutHDRSwapChain();
			if (settings.enableHDR && !oldEnableHDR) {
				logger::info("HDR: enableHDR changed to: true");
				UpdateHDRData();
				UpdateSwapChainColorSpace();
			} else if (!settings.enableHDR && oldEnableHDR) {
				logger::info("HDR: enableHDR changed to: false");
				UpdateHDRData();
				UpdateSwapChainColorSpace();
			}
		}
	}

	if (auto _tt = Util::HoverTooltipWrapper()) {
		if (!swapChainSupportsHDR) {
			ImGui::TextUnformatted(T(TKEY("enable_hdr_tooltip_sdr_swap_chain"), "The game's swap chain is 8-bit SDR, so HDR output is unavailable this session."));
		} else if (isHDRMonitor) {
			ImGui::TextUnformatted(T(TKEY("enable_hdr_tooltip"), "Enable HDR output. Matches vanilla visuals with extended dynamic range."));
		} else if (isHDRCapableMonitor) {
			ImGui::TextUnformatted(T(TKEY("enable_hdr_tooltip_windows_off"), "Monitor supports HDR but Windows HDR is off. Enable HDR in Windows Display Settings, then restart the game."));
		} else {
			ImGui::TextUnformatted(T(TKEY("enable_hdr_tooltip_not_detected"), "HDR display not detected. Use Advanced button to override."));
		}
	}

	if (!swapChainSupportsHDR) {
		ImGui::Spacing();
		Util::Text::WrappedWarning(T(TKEY("sdr_swap_chain_warning"), "HDR is unavailable: the game's swap chain is 8-bit SDR, so HDR output would look grey and washed out."));
		Util::Text::WrappedWarning(T(TKEY("sdr_swap_chain_warning_detail"), "Another mod (an ENB or ReShade d3d11.dll, a display tweak) may be creating the swap chain. Your Enable HDR choice is kept and returns once the swap chain supports HDR."));
	}

	// Advanced override button — shown when HDR is neither active nor auto-detected
	if (!isHDRMonitor && !oldEnableHDR && swapChainSupportsHDR) {
		ImGui::SameLine();
		if (Util::Button(T(TKEY("advanced"), "Advanced"))) {
			bool dontShowWarning;
			{
				std::lock_guard<std::mutex> lock(settingsMutex);
				dontShowWarning = settings.dontShowHDRWarning;
			}
			if (!dontShowWarning) {
				pendingHDREnable = true;
				showHDRWarningPopup = true;
				ImGui::OpenPopup(hdrWarningPopupTitle.c_str());
			} else {
				// User previously dismissed warnings, enable directly
				{
					std::lock_guard<std::mutex> lock(settingsMutex);
					settings.enableHDR = true;
					logger::info("HDR: enableHDR changed to: true (advanced override, warning suppressed)");
					HoldHDROffWithoutHDRSwapChain();
					UpdateHDRData();
					UpdateSwapChainColorSpace();
				}
			}
		}
		if (auto _tt = Util::HoverTooltipWrapper()) {
			if (isHDRCapableMonitor) {
				ImGui::TextUnformatted(T(TKEY("advanced_tooltip_enable_windows_hdr"), "Enable Windows HDR instead of forcing it here."));
			} else {
				ImGui::TextUnformatted(T(TKEY("advanced_tooltip_force_enable"), "Force enable HDR even without detection (not recommended)."));
			}
		}
	}

	{
		std::lock_guard<std::mutex> lock(settingsMutex);
		if (!isHDRMonitor && settings.enableHDR) {
			ImGui::Spacing();
			Util::Text::WrappedWarning(T(TKEY("enabled_without_detected_display"), "HDR is enabled but no HDR display was detected."));
		}
	}

	if (auto popup = Util::CenteredPopupModal(hdrWarningPopupTitle.c_str(), &showHDRWarningPopup, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
		// Prevent background dimming by pushing lower modal dimming
		ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);

		Util::Text::Warning(T(TKEY("force_enable_hdr_warning"), "WARNING: Force Enable HDR"));
		ImGui::Separator();
		ImGui::Spacing();
		Util::Text::WrappedWarning(T(TKEY("force_enable_hdr_detected_warning"), "HDR was not detected on your monitor."));
		Util::Text::WrappedWarning(T(TKEY("force_enable_hdr_sdr_warning"), "The game will look VERY WRONG on an SDR (standard) display."));
		ImGui::Spacing();
		ImGui::TextWrapped("%s", T(TKEY("force_enable_hdr_confirm"), "Only proceed if you have an HDR-capable display that was not detected correctly."));
		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		const auto buttonWidthForLabel = [](const char* label) {
			return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
		};
		const char* forceEnableLabel = T(TKEY("force_enable_hdr"), "Force Enable HDR");
		const char* cancelLabel = T(TKEY("cancel"), "Cancel");
		const float buttonWidth = std::max({ ThemeManager::Constants::POPUP_BUTTON_WIDTH * Util::GetUIScale(),
			buttonWidthForLabel(forceEnableLabel),
			buttonWidthForLabel(cancelLabel) });

		if (Util::Button(forceEnableLabel, ImVec2(buttonWidth, 0))) {
			{
				std::lock_guard<std::mutex> lock(settingsMutex);
				settings.enableHDR = true;
				logger::info("HDR: enableHDR changed to: true (forced override)");
				HoldHDROffWithoutHDRSwapChain();
				UpdateHDRData();
				UpdateSwapChainColorSpace();
			}
			showHDRWarningPopup = false;
			pendingHDREnable = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (Util::Button(cancelLabel, ImVec2(buttonWidth, 0))) {
			{
				std::lock_guard<std::mutex> lock(settingsMutex);
				settings.enableHDR = false;
			}
			showHDRWarningPopup = false;
			pendingHDREnable = false;
			ImGui::CloseCurrentPopup();
		}

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		bool dontShowWarning;
		{
			std::lock_guard<std::mutex> lock(settingsMutex);
			dontShowWarning = settings.dontShowHDRWarning;
		}
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, ImGui::GetStyle().FramePadding.y * 0.5f));
		ImGui::SetWindowFontScale(0.9f);
		if (ImGui::Checkbox(T(TKEY("dont_show_again"), "Don't show me this again"), &dontShowWarning)) {
			std::lock_guard<std::mutex> lock(settingsMutex);
			settings.dontShowHDRWarning = dontShowWarning;
		}
		ImGui::SetWindowFontScale(1.0f);
		ImGui::PopStyleVar();

		ImGui::PopStyleVar();
	}

	bool isHDREnabled;
	{
		std::lock_guard<std::mutex> lock(settingsMutex);
		isHDREnabled = settings.enableHDR;
	}

	if (isHDREnabled) {
		ImGui::Spacing();

		uint oldPaperWhite;
		uint currentPaperWhite;
		uint oldPeakNits;
		uint currentPeakNits;
		{
			std::lock_guard<std::mutex> lock(settingsMutex);
			oldPaperWhite = settings.hdrPaperWhite;
			currentPaperWhite = settings.hdrPaperWhite;
			oldPeakNits = settings.hdrPeakNits;
			currentPeakNits = settings.hdrPeakNits;
		}

		ImGui::SliderInt(T(TKEY("paper_white_nits"), "Paper White (nits)"), reinterpret_cast<int*>(&currentPaperWhite), 80, 500, "%d", ImGuiSliderFlags_AlwaysClamp);
		{
			std::lock_guard<std::mutex> lock(settingsMutex);
			if (currentPaperWhite >= settings.hdrPeakNits) {
				currentPaperWhite = settings.hdrPeakNits - 1;
			}
			settings.hdrPaperWhite = currentPaperWhite;
			if (oldPaperWhite != settings.hdrPaperWhite) {
				UpdateHDRData();
			}
		}
		if (auto _tt = Util::HoverTooltipWrapper()) {
			ImGui::TextUnformatted(T(TKEY("paper_white_tooltip_0"), "How bright SDR white appears on your HDR display."));
			ImGui::TextUnformatted(T(TKEY("paper_white_tooltip_1"), "203 nits is the ITU BT.2408 reference. Increase for a brighter image."));
		}

		// Under AutoHDR, show the capped range without overwriting the stored native peak unless edited
		const bool autoHDRActive = globals::features::effects11.ReplacedTonemapperThisFrame();
		const uint peakSliderMax = autoHDRActive ? kAutoHDRMaxNits : kHdrPeakNitsMax;
		int displayedPeakNits = static_cast<int>(std::min(currentPeakNits, peakSliderMax));
		// Logarithmic spreads the common 600-1000 nit range across more of the native slider
		if (ImGui::SliderInt(T(TKEY("peak_brightness_nits"), "Peak Brightness (nits)"), &displayedPeakNits, kHdrPeakNitsMin, peakSliderMax, "%d",
				ImGuiSliderFlags_AlwaysClamp | (autoHDRActive ? ImGuiSliderFlags_None : ImGuiSliderFlags_Logarithmic)))
			currentPeakNits = static_cast<uint>(displayedPeakNits);
		{
			std::lock_guard<std::mutex> lock(settingsMutex);
			if (currentPeakNits <= settings.hdrPaperWhite) {
				currentPeakNits = settings.hdrPaperWhite + 1;
			}
			settings.hdrPeakNits = currentPeakNits;
			if (oldPeakNits != settings.hdrPeakNits) {
				UpdateHDRData();
			}
		}
		if (auto _tt = Util::HoverTooltipWrapper()) {
			ImGui::TextUnformatted(T(TKEY("peak_brightness_tooltip_0"), "Maximum brightness your display can produce."));
			ImGui::TextUnformatted(T(TKEY("peak_brightness_tooltip_1"), "Set to match your display's actual peak brightness."));
		}

		if (autoHDRActive)
			Util::Text::WrappedWarning(T(TKEY("auto_hdr_peak_cap"), "Effects11 AutoHDR is active: peak brightness is capped at %u nits."), kAutoHDRMaxNits);

		ImGui::TextDisabled(T(TKEY("display_reports_max_nits"), "Display reports: %.0f nits max"), cachedDisplayMaxLuminance);
		if (auto _tt = Util::HoverTooltipWrapper()) {
			ImGui::TextUnformatted(T(TKEY("display_reports_max_nits_tooltip_0"), "Reported by OS/driver (DXGI MaxLuminance), not a direct meter reading."));
			ImGui::TextUnformatted(T(TKEY("display_reports_max_nits_tooltip_1"), "It may be EDID metadata and can differ from real highlight peak output."));
			ImGui::TextUnformatted(T(TKEY("display_reports_max_nits_tooltip_2"), "Treat this as a starting point and tune Peak Brightness as needed."));
		}
	}

	// UI brightness slider - only shown when HDR is enabled
	ImGui::Spacing();
	{
		std::lock_guard<std::mutex> lock(settingsMutex);
		if (settings.enableHDR) {
			float oldUIBrightness = settings.hdrUIBrightness;
			float currentUIBrightness = settings.hdrUIBrightness;

			ImGui::SliderFloat(T(TKEY("ui_brightness_multiplier"), "UI Brightness Multiplier"), &currentUIBrightness, 0.5f, 5.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
			if (oldUIBrightness != currentUIBrightness) {
				settings.hdrUIBrightness = currentUIBrightness;
				UpdateHDRData();
			}
			if (auto _tt = Util::HoverTooltipWrapper()) {
				ImGui::TextUnformatted(T(TKEY("ui_brightness_multiplier_tooltip_0"), "UI brightness = Paper White x this multiplier in HDR mode."));
				ImGui::TextUnformatted(T(TKEY("ui_brightness_multiplier_tooltip_1"), "1.00x = UI renders at Paper White brightness. Higher values make UI brighter relative to scene content."));
				ImGui::TextUnformatted(T(TKEY("ui_brightness_multiplier_tooltip_2"), "Note: Main menu and loading screens always render at Paper White brightness."));
			}
		}
	}
}

#undef I18N_KEY_PREFIX

void HDRDisplay::SaveSettings(json& o_json)
{
	std::lock_guard<std::mutex> lock(settingsMutex);
	o_json = settings;
	if (hdrHeldOffBySwapChain)
		o_json["enableHDR"] = true;
}

void HDRDisplay::LoadSettings(json& o_json)
{
	std::lock_guard<std::mutex> lock(settingsMutex);

	bool oldEnableHDR = settings.enableHDR;

	settings = o_json;
	settings.hdrPeakNits = std::clamp(settings.hdrPeakNits, kHdrPeakNitsMin, kHdrPeakNitsMax);
	settings.hdrPaperWhite = std::clamp(settings.hdrPaperWhite, 80u, settings.hdrPeakNits - 1);
	settings.hdrUIBrightness = std::isfinite(settings.hdrUIBrightness) ? std::clamp(settings.hdrUIBrightness, 0.5f, 5.0f) : 1.0f;
	hdrHeldOffBySwapChain = false;
	HoldHDROffWithoutHDRSwapChain();

	// Defer auto-detection to SetupResources where the swap chain is available.
	// DetectHDR() needs globals::d3d::swapChain which isn't valid during early plugin init.
	// hdrAutoDetected starts false in defaults and is only set true after auto-detect
	// completes in SetupResources, so this correctly triggers on first launch even
	// when the default config was auto-generated with enableHDR: false.
	if (!settings.hdrAutoDetected) {
		pendingAutoDetect = true;
		logger::info("[HDR] Auto-detection not yet run - deferring to SetupResources");
	}

	if (settings.enableHDR != oldEnableHDR) {
		UpdateHDRData();
		UpdateSwapChainColorSpace();
	}
}

void HDRDisplay::RestoreDefaultSettings()
{
	bool hdrMonitor = DetectHDR();
	std::lock_guard<std::mutex> lock(settingsMutex);
	const bool oldEnableHDR = settings.enableHDR;
	settings.enableHDR = hdrMonitor;
	settings.hdrPaperWhite = 203;
	settings.hdrPeakNits = 1000;
	settings.hdrUIBrightness = 1.0f;
	settings.dontShowHDRWarning = false;
	hdrHeldOffBySwapChain = false;
	HoldHDROffWithoutHDRSwapChain();
	if (settings.enableHDR != oldEnableHDR) {
		UpdateHDRData();
		UpdateSwapChainColorSpace();
	}
}

void HDRDisplay::PreCreateRenderTargets()
{
	// Prefs ini is read after plugin load and may clear this; upgrades HDR targets to fp16.
	auto setting = RE::GetINISetting("bUse64bitsHDRRenderTarget:Display");
	if (setting) {
		setting->data.b = true;
		logger::info("[HDR Display] Enabled bUse64bitsHDRRenderTarget - all required render targets will use R16G16B16A16_FLOAT");
	} else {
		logger::warn("[HDR Display] bUse64bitsHDRRenderTarget ini setting not found");
	}
}

void HDRDisplay::PostPostLoad()
{
	// When Upscaling is loaded it installs equivalent hooks for these same addresses in its own
	// PostPostLoad. Only install here when Upscaling is absent.
	if (!globals::features::upscaling.loaded) {
		logger::info("[HDR Display] Installing HDR pipeline hooks (Upscaling not loaded)");
		stl::detour_thunk<HDR_MenuManagerDrawInterfaceStartHook>(REL::RelocationID(79947, 82084));
		stl::write_thunk_call<HDR_Main_PostProcessing>(REL::RelocationID(100430, 107148).address() + REL::Relocate(0x1F0, 0x1E7));
	}

	stl::detour_thunk<HDR_Movie_Draw>(REL::RelocationID(87907, 90279));
}

void HDRDisplay::SetupResources()
{
	if (hdrTexture || outputTexture || uiTexture || hdrDataCB) {
		DestroyResources();
	}

	DetectHDR();

	presentFormat = GetPresentSwapChainFormat();
	swapChainSupportsHDR = presentFormat == DXGI_FORMAT_UNKNOWN || presentFormat == DXGI_FORMAT_R10G10B10A2_UNORM || presentFormat == DXGI_FORMAT_R16G16B16A16_FLOAT;
	logger::info("[HDR] Presenting swap chain format: {}", GetSwapChainFormatName(presentFormat));

	{
		std::lock_guard<std::mutex> lock(settingsMutex);
		if (pendingAutoDetect) {
			pendingAutoDetect = false;
			settings.enableHDR = isHDRMonitor;
			settings.hdrAutoDetected = true;
			logger::info("[HDR] Auto-configured HDR based on display: {}", isHDRMonitor ? "enabled" : "disabled");
		}
		HoldHDROffWithoutHDRSwapChain();
	}

	cachedDisplayMaxLuminance = GetDisplayMaxLuminance();

	// Set up swap chain color space BEFORE querying format and creating textures
	// This ensures outputTexture matches the actual swap chain format for CopyResource
	UpdateSwapChainColorSpace();

	hdrDataCB = new ConstantBuffer(ConstantBufferDesc<HDRDataCB>(), "HDR::DataCB");

	UpdateHDRData();

	GetHDROutputCS();
	GetUIBrightnessCS();

	if (settings.enableHDR)
		CreateHDRTextures();
}

void HDRDisplay::CreateHDRTextures()
{
	auto renderer = globals::game::renderer;
	auto& main = renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGETS::kMAIN];

	D3D11_TEXTURE2D_DESC texDesc{};
	D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
	D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};

	main.texture->GetDesc(&texDesc);
	main.SRV->GetDesc(&srvDesc);
	main.UAV->GetDesc(&uavDesc);

	// Get the actual swap chain format for output texture
	DXGI_FORMAT swapChainFormat = DXGI_FORMAT_R10G10B10A2_UNORM;  // HDR format
	DXGI_SWAP_CHAIN_DESC scDesc;
	if (const HRESULT scHr = globals::d3d::swapChain->GetDesc(&scDesc); SUCCEEDED(scHr)) {
		swapChainFormat = scDesc.BufferDesc.Format;
		logger::info("[HDR] Swap chain format: {} ({})", (int)swapChainFormat, GetSwapChainFormatName(swapChainFormat));
	} else {
		// F1544 (logging only): this failure was silent; the output texture then assumes R10G10B10A2_UNORM, as before.
		logger::warn("[HDR log] CreateHDRTextures: swap chain GetDesc failed hr=0x{:08X}; output texture assumes R10G10B10A2_UNORM", static_cast<uint32_t>(scHr));
	}

	texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	srvDesc.Format = texDesc.Format;
	uavDesc.Format = texDesc.Format;

	hdrTexture = new Texture2D(texDesc, "HDR::HdrTexture");
	hdrTexture->CreateSRV(srvDesc);
	hdrTexture->CreateUAV(uavDesc);

	// RTV so ISHDR can render directly into this float texture
	D3D11_RENDER_TARGET_VIEW_DESC hdrRtvDesc{};
	hdrRtvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	hdrRtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
	hdrRtvDesc.Texture2D.MipSlice = 0;
	hdrTexture->CreateRTV(hdrRtvDesc);

	// Output texture must match the swap chain format: ApplyHDR does
	// CopyResource(backBuffer, outputTexture) and CopyResource requires identical formats.
	texDesc.Format = swapChainFormat;
	srvDesc.Format = texDesc.Format;
	uavDesc.Format = texDesc.Format;

	outputTexture = new Texture2D(texDesc, "HDR::OutputTexture");
	outputTexture->CreateSRV(srvDesc);
	outputTexture->CreateUAV(uavDesc);

	// UI texture for separate UI rendering
	// Use R8G8B8A8_UNORM (8-bit SDR) - vanilla UI is SDR and 8-bit precision
	// naturally truncates near-black ghost bar artifacts to zero
	D3D11_TEXTURE2D_DESC uiTexDesc = texDesc;
	uiTexDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	uiTexDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;

	D3D11_SHADER_RESOURCE_VIEW_DESC uiSrvDesc = srvDesc;
	uiSrvDesc.Format = uiTexDesc.Format;

	D3D11_UNORDERED_ACCESS_VIEW_DESC uiUavDesc = uavDesc;
	uiUavDesc.Format = uiTexDesc.Format;

	uiTexture = new Texture2D(uiTexDesc, "HDR::UiTexture");
	uiTexture->CreateSRV(uiSrvDesc);
	uiTexture->CreateUAV(uiUavDesc);

	D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
	rtvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
	rtvDesc.Texture2D.MipSlice = 0;
	uiTexture->CreateRTV(rtvDesc);

	// F1544 (logging only): where each layer lives once HDR is on.
	{
		auto& fbRT = renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGETS::kFRAMEBUFFER];
		logger::info("[HDR log] HDR textures made at frame {}: scene hdrTexture {}, outputTexture {} (CopyResource'd over the whole back buffer), UI buffer {} (Scaleform menus and ImGui are redirected here, then composited by HDROutputCS), game kFRAMEBUFFER {}, kMAIN {}",
			HDRLogFrame(), ResourceFormatForLog(hdrTexture->resource.get()), ResourceFormatForLog(outputTexture->resource.get()),
			ResourceFormatForLog(uiTexture->resource.get()), ResourceFormatForLog(fbRT.texture), ResourceFormatForLog(main.texture));
	}

	UpgradeLDRRenderTargets();
}

void HDRDisplay::BeginUIRendering()
{
	// Skip if D3D12 frame gen is active - it has its own UI buffer handling
	if (globals::features::upscaling.d3d12SwapChainActive)
		return;

	if (renderingUI)
		return;

	if (!uiTexture || !uiTexture->rtv)
		return;

	auto context = globals::d3d::context;

	if (savedRTV) {
		savedRTV->Release();
		savedRTV = nullptr;
	}
	if (savedDSV) {
		savedDSV->Release();
		savedDSV = nullptr;
	}

	context->OMGetRenderTargets(1, &savedRTV, &savedDSV);

	// Do NOT clear - vanilla UI has already rendered to uiTexture via SetUIBuffer()
	// Just ensure ImGui also renders to the same texture
	ID3D11RenderTargetView* rtv = uiTexture->rtv.get();
	context->OMSetRenderTargets(1, &rtv, nullptr);

	renderingUI = true;
}

void HDRDisplay::EndUIRendering()
{
	if (globals::features::upscaling.d3d12SwapChainActive)
		return;

	if (!renderingUI)
		return;

	auto context = globals::d3d::context;

	context->OMSetRenderTargets(1, &savedRTV, savedDSV);

	if (savedRTV) {
		savedRTV->Release();
		savedRTV = nullptr;
	}
	if (savedDSV) {
		savedDSV->Release();
		savedDSV = nullptr;
	}

	renderingUI = false;
}

void HDRDisplay::RedirectFramebuffer()
{
	if (!settings.enableHDR || !hdrTexture || !hdrTexture->rtv)
		return;

	if (!GetHDROutputCS())
		return;

	if (framebufferRedirected)
		return;

	auto& fb = globals::game::renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGET::kFRAMEBUFFER];

	savedFramebufferTexture = fb.texture;
	savedFramebufferSRV = fb.SRV;
	savedFramebufferRTV = fb.RTV;

	// Redirect to hdrTexture (R16G16B16A16_FLOAT) so ISHDR can write values >1.0
	fb.texture = reinterpret_cast<ID3D11Texture2D*>(hdrTexture->resource.get());
	fb.SRV = hdrTexture->srv.get();
	fb.RTV = hdrTexture->rtv.get();

	framebufferRedirected = true;
}

void HDRDisplay::RestoreFramebuffer()
{
	if (!framebufferRedirected)
		return;

	auto& fb = globals::game::renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGET::kFRAMEBUFFER];

	fb.texture = savedFramebufferTexture;
	fb.SRV = savedFramebufferSRV;
	fb.RTV = savedFramebufferRTV;

	savedFramebufferTexture = nullptr;
	savedFramebufferSRV = nullptr;
	savedFramebufferRTV = nullptr;
	framebufferRedirected = false;
}

bool HDRDisplay::IsFGCompositingThisFrame() const
{
	return globals::features::upscaling.ShouldUseFrameGenerationThisFrame();
}

HDRDisplay::D3D12UIBufferMode HDRDisplay::GetD3D12UIBufferMode()
{
	D3D12UIBufferMode mode;
	if (!globals::features::upscaling.d3d12SwapChainActive)
		return mode;

	const bool hdrReady = loaded && settings.enableHDR && hdrDataCB && outputTexture;
	const bool hdrShaderAvailable = hdrReady && GetHDROutputCS() != nullptr;

	mode.useUIBuffer = hdrShaderAvailable || IsFGCompositingThisFrame();
	mode.useFallbackCopy = hdrReady && !hdrShaderAvailable;
	return mode;
}

bool HDRDisplay::ShouldUseD3D12UIBuffer()
{
	return GetD3D12UIBufferMode().useUIBuffer;
}

void HDRDisplay::SetUIBuffer()
{
	auto& fb = globals::game::renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGET::kFRAMEBUFFER];

	// D3D12 swap chain path: route UI to uiBufferWrapped only when a compositor
	// (ApplyHDR or FFX FG UI composition) will read it; otherwise render UI
	// directly into the wrapped back buffer so it survives Present when both
	// compositors are skipped (HDR unloaded + FG off/paused). If HDR is loaded
	// but the shader is missing, keep UI in kFRAMEBUFFER so the ApplyHDR
	// fallback copy carries it to the wrapped back buffer.
	if (globals::features::upscaling.d3d12SwapChainActive) {
		auto& upscaling = globals::features::upscaling;
		if (!upscaling.dx12SwapChain.swapChainBufferWrapped || !upscaling.dx12SwapChain.swapChainBufferWrapped->rtv) {
			NoteUITarget(0, fb.RTV);  // F1544 logging only
			return;
		}

		const auto uiBufferMode = GetD3D12UIBufferMode();

		if (uiBufferMode.useUIBuffer && (!upscaling.dx12SwapChain.uiBufferWrapped || !upscaling.dx12SwapChain.uiBufferWrapped->rtv)) {
			NoteUITarget(1, fb.RTV);  // F1544 logging only
			return;
		}

		ID3D11RenderTargetView* targetRTV = uiBufferMode.useUIBuffer ?
		                                        upscaling.dx12SwapChain.uiBufferWrapped->rtv :
		                                    uiBufferMode.useFallbackCopy ? fb.RTV :
		                                                                   upscaling.dx12SwapChain.swapChainBufferWrapped->rtv;
		NoteUITarget(uiBufferMode.useUIBuffer ? 2 : (uiBufferMode.useFallbackCopy ? 3 : 4), targetRTV);  // F1544 logging only

		if (uiBufferMode.useUIBuffer) {
			float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			globals::profiler->BeginPass("HDRDisplay::ClearUI");
			globals::d3d::context->ClearRenderTargetView(targetRTV, clearColor);
			globals::profiler->EndPass();
		}

		fb.RTV = targetRTV;
		globals::d3d::context->OMSetRenderTargets(1, &fb.RTV, nullptr);
		return;
	}

	// SDR mode: vanilla UI composites directly to kFRAMEBUFFER, no redirect needed
	if (!settings.enableHDR) {
		NoteUITarget(5, fb.RTV);  // F1544 logging only
		return;
	}

	// Don't redirect if the HDR compute shader isn't available - vanilla UI path works without it
	if (!GetHDROutputCS()) {
		NoteUITarget(6, fb.RTV);  // F1544 logging only
		return;
	}

	if (!uiTexture || !uiTexture->rtv || !hdrDataCB || !outputTexture) {
		NoteUITarget(7, fb.RTV);  // F1544 logging only
		return;
	}

	NoteUITarget(8, uiTexture->rtv.get());  // F1544 logging only

	if (!savedFramebufferRTV) {
		savedFramebufferRTV = fb.RTV;
	}

	float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	globals::profiler->BeginPass("HDRDisplay::ClearUI");
	globals::d3d::context->ClearRenderTargetView(uiTexture->rtv.get(), clearColor);
	globals::profiler->EndPass();

	fb.RTV = uiTexture->rtv.get();
	globals::d3d::context->OMSetRenderTargets(1, &fb.RTV, nullptr);
}

bool HDRDisplay::UsesDeferredPresentComposite() const
{
	return loaded && settings.enableHDR &&
	       !globals::features::upscaling.d3d12SwapChainActive && uiTexture && uiTexture->rtv && hdrOutputCS;
}

void HDRDisplay::SyncFramebufferUIRedirect()
{
	if (!uiTexture || !uiTexture->rtv)
		return;

	auto& fb = globals::game::renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGET::kFRAMEBUFFER];
	if (!savedFramebufferRTV && fb.RTV != uiTexture->rtv.get())
		savedFramebufferRTV = fb.RTV;
	fb.RTV = uiTexture->rtv.get();
	globals::d3d::context->OMSetRenderTargets(1, &fb.RTV, nullptr);
}

namespace
{
	struct PresentSuppressionScope
	{
		PresentSuppressionScope() { globals::features::hdrDisplay.SetPresentSuppressed(true); }
		~PresentSuppressionScope() { globals::features::hdrDisplay.SetPresentSuppressed(false); }
	};

	struct SwapChainPresentBottom
	{
		static HRESULT WINAPI thunk(IDXGISwapChain* This, UINT SyncInterval, UINT Flags)
		{
			if (globals::features::hdrDisplay.IsPresentSuppressed())
				return S_OK;

			if (!globals::features::upscaling.d3d12SwapChainActive)
				globals::features::screenshotFeature.ProcessCaptureRequest();

			return TimedPresent(This, SyncInterval, Flags);
		}

		/** @brief Calls the real Present and folds its CPU wait into State::smoothPresentTimeMs. */
		static HRESULT TimedPresent(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags)
		{
			LARGE_INTEGER frequency, presentStart, presentEnd;
			QueryPerformanceFrequency(&frequency);
			QueryPerformanceCounter(&presentStart);
			const HRESULT presentResult = func(swapChain, syncInterval, flags);
			QueryPerformanceCounter(&presentEnd);
			const float presentMs = static_cast<float>(static_cast<double>(presentEnd.QuadPart - presentStart.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart));
			auto& smoothPresentTimeMs = globals::state->smoothPresentTimeMs;
			smoothPresentTimeMs = smoothPresentTimeMs * 0.95f + presentMs * 0.05f;
			return presentResult;
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	// hold.13 (report 349): our extra Present detour on top of another plugin's (see EnsureComposeBeforeOverlays).
	struct SwapChainPresentComposeTop
	{
		static HRESULT WINAPI thunk(IDXGISwapChain* This, UINT SyncInterval, UINT Flags)
		{
			globals::features::hdrDisplay.ComposeBeforeOverlays();
			return func(This, SyncInterval, Flags);
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};

	HMODULE ModuleOfAddress(const void* a_address)
	{
		HMODULE module = nullptr;
		if (!a_address || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
							  reinterpret_cast<LPCWSTR>(a_address), &module))
			return nullptr;
		return module;
	}

	// Where a call to a_code really lands: follows the jumps a hook writes at a function's start (E9 rel32, FF 25 [rip],
	// 48 FF 25 [rip]), at most 6 hops. Modder 2's MUST: the bytes can run into the next page and the [rip] slot is another
	// address, so every read is under SEH; a fault returns the last good address. Plain C, no C++ objects in this frame.
	const void* FollowHookJumps(const void* a_code)
	{
		const void* good = a_code;
		__try {
			for (int hop = 0; hop < 6 && a_code; hop++) {
				const unsigned char* b = static_cast<const unsigned char*>(a_code);
				const void* next = nullptr;
				if (b[0] == 0xE9) {
					next = b + 5 + *reinterpret_cast<const int*>(b + 1);
				} else if (b[0] == 0xFF && b[1] == 0x25) {
					next = *reinterpret_cast<void* const*>(b + 6 + *reinterpret_cast<const int*>(b + 2));
				} else if (b[0] == 0x48 && b[1] == 0xFF && b[2] == 0x25) {
					next = *reinterpret_cast<void* const*>(b + 7 + *reinterpret_cast<const int*>(b + 3));
				} else {
					break;
				}
				a_code = next;
				good = next;
			}
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return good;
		}
		return good;
	}

	// Modder 2's SHOULD: only go above overlay UIs that draw onto the back buffer in their own Present hook. Never above a
	// d3d11/dxgi/d3d12/dinput8 proxy (ENB, ReShade...), which wraps the swap chain itself.
	bool IsOverlayUIModule(const std::string& a_name)
	{
		std::string n = a_name;
		std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return n == "magelight.dll" || n == "prismaui.dll" || n == "gameoverlayrenderer64.dll";
	}

	std::string ModuleName(HMODULE a_module)
	{
		wchar_t path[MAX_PATH]{};
		if (!a_module || !GetModuleFileNameW(a_module, path, MAX_PATH))
			return "an unknown module";
		const wchar_t* name = wcsrchr(path, L'\\');
		name = name ? name + 1 : path;
		char utf8[MAX_PATH * 3]{};
		WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, static_cast<int>(sizeof(utf8)), nullptr, nullptr);
		return utf8;
	}

	// Vtable slot 35 — patches alpha blend to [One, InvSrcAlpha, Add] when UI is composited from a
	// separate buffer. Mods using [InvSrcAlpha, Zero] (e.g. IED) write alpha*(1-alpha) instead
	// of alpha, causing ~94% scene bleed through opaque windows in the HDROutputCS composite.
	struct ID3D11DeviceContext_OMSetBlendState
	{
		static void WINAPI thunk(ID3D11DeviceContext* This, ID3D11BlendState* pBlendState, const FLOAT BlendFactor[4], UINT SampleMask)
		{
			if (pBlendState) {
				auto& hdr = globals::features::hdrDisplay;
				const bool d3d11HdrCapture = hdr.loaded && hdr.settings.enableHDR && hdr.uiTexture;
				const bool fgCapture = globals::features::upscaling.d3d12SwapChainActive;
				if (d3d11HdrCapture || fgCapture)
					pBlendState = hdr.GetPatchedAlphaBlendState(pBlendState);
			}
			func(This, pBlendState, BlendFactor, SampleMask);
		}
		static inline REL::Relocation<decltype(thunk)> func;
	};
}

void HDRDisplay::InstallSwapChainPresentHooks(IDXGISwapChain* swapChain, std::uintptr_t originalPresent)
{
	stl::detour_vfunc<8, SwapChainPresentBottom>(swapChain, originalPresent);
	stl::detour_vfunc<35, ID3D11DeviceContext_OMSetBlendState>(globals::d3d::context);
}

ID3D11BlendState* HDRDisplay::GetPatchedAlphaBlendState(ID3D11BlendState* original)
{
	auto it = patchedBlendStateCache.find(original);
	if (it != patchedBlendStateCache.end())
		return it->second.patched ? it->second.patched.get() : original;

	auto& entry = patchedBlendStateCache[original];
	entry.original.copy_from(original);

	D3D11_BLEND_DESC desc{};
	original->GetDesc(&desc);

	const int slotCount = desc.IndependentBlendEnable ? 8 : 1;
	bool needsPatch = false;
	for (int i = 0; i < slotCount; i++) {
		const auto& rt = desc.RenderTarget[i];
		if (rt.BlendEnable &&
			(rt.SrcBlendAlpha != D3D11_BLEND_ONE ||
				rt.DestBlendAlpha != D3D11_BLEND_INV_SRC_ALPHA ||
				rt.BlendOpAlpha != D3D11_BLEND_OP_ADD)) {
			needsPatch = true;
			break;
		}
	}

	if (!needsPatch) {
		return original;
	}

	for (int i = 0; i < slotCount; i++) {
		auto& rt = desc.RenderTarget[i];
		if (rt.BlendEnable) {
			rt.SrcBlendAlpha = D3D11_BLEND_ONE;
			rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
			rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		}
	}
	if (!desc.IndependentBlendEnable) {
		for (int i = 1; i < 8; i++)
			desc.RenderTarget[i] = desc.RenderTarget[0];
	}

	winrt::com_ptr<ID3D11BlendState> patched;
	if (const HRESULT blendHr = globals::d3d::device->CreateBlendState(&desc, patched.put()); FAILED(blendHr)) {
		logger::warn("[HDR log] UI alpha blend patch: CreateBlendState failed hr=0x{:08X}; the UI keeps the unpatched blend state", static_cast<uint32_t>(blendHr));  // F1544 logging only
		return original;
	}

	auto* raw = patched.get();
	entry.patched = std::move(patched);
	return raw;
}

HRESULT HDRDisplay::PresentToSwapChain(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags)
{
	globals::features::screenshotFeature.ProcessCaptureRequest();
	return SwapChainPresentBottom::TimedPresent(swapChain, syncInterval, flags);
}

void HDRDisplay::DrawImGuiForPresent(bool frameGenActive, bool hdrReady)
{
	if (frameGenActive) {
		auto& data = globals::game::renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGET::kFRAMEBUFFER];
		globals::d3d::context->OMSetRenderTargets(1, &data.RTV, nullptr);
	} else if (hdrReady && uiTexture && uiTexture->rtv && uiTexture->resource) {
		ID3D11RenderTargetView* uiRTV = uiTexture->rtv.get();
		D3D11_TEXTURE2D_DESC texDesc{};
		uiTexture->resource->GetDesc(&texDesc);

		if (texDesc.Width > 0) {
			globals::d3d::context->OMSetRenderTargets(1, &uiRTV, nullptr);

			D3D11_VIEWPORT uiViewport{};
			uiViewport.Width = static_cast<float>(texDesc.Width);
			uiViewport.Height = static_cast<float>(texDesc.Height);
			uiViewport.MinDepth = 0.0f;
			uiViewport.MaxDepth = 1.0f;
			globals::d3d::context->RSSetViewports(1, &uiViewport);
		}
	} else {
		auto& data = globals::game::renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGET::kFRAMEBUFFER];
		globals::d3d::context->OMSetRenderTargets(1, &data.RTV, nullptr);
	}
}

void HDRDisplay::RunHDRBeforePresentChain(bool hdrReady)
{
	if (!hdrReady)
		return;

	ID3D11RenderTargetView* nullRTV = nullptr;
	globals::d3d::context->OMSetRenderTargets(1, &nullRTV, nullptr);
	ApplyHDR();
}

HRESULT HDRDisplay::RunPresentChainWithHDR(
	IDXGISwapChain* swapChain,
	UINT syncInterval,
	UINT flags,
	bool hdrReady,
	bool frameGenActive,
	const std::function<HRESULT(IDXGISwapChain*, UINT, UINT)>& presentChain)
{
	if (UsesDeferredPresentComposite()) {
		SyncFramebufferUIRedirect();
		{
			PresentSuppressionScope suppress;
			const HRESULT suppressedResult = presentChain(swapChain, syncInterval, flags);
			if (FAILED(suppressedResult))
				logger::warn("Suppressed presentChain returned {:08X} (expected S_OK)", static_cast<unsigned>(suppressedResult));
		}

		ID3D11RenderTargetView* nullRTV = nullptr;
		globals::d3d::context->OMSetRenderTargets(1, &nullRTV, nullptr);
		ApplyHDR();
		const HRESULT retval = PresentToSwapChain(swapChain, syncInterval, flags);
		ClearUIBuffer();
		return retval;
	}

	RunHDRBeforePresentChain(hdrReady);

	if (hdrReady) {
		if (!frameGenActive) {
			ClearUIBuffer();
		}
		auto& data = globals::game::renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGET::kFRAMEBUFFER];
		globals::d3d::context->OMSetRenderTargets(1, &data.RTV, nullptr);
	}

	return presentChain(swapChain, syncInterval, flags);
}

void HDRDisplay::EnsureComposeBeforeOverlays()
{
	auto* swapChain = globals::d3d::swapChain;
	if (composeTopInstalled && swapChain && !composeTopNewChainLogged && *reinterpret_cast<void**>(swapChain) != composeTopVTable) {
		composeTopNewChainLogged = true;      // Modder 2's SHOULD: once a session only; a new swap chain is not hooked again
		logger::warn("[HDR] the swap chain changed after the compose hook went on; overlay menus may vanish again with HDR on until the game restarts");
	}
	if (composeTopFailed || composeTopInstalled || !loaded || !settings.enableHDR || !UsesDeferredPresentComposite())
		return;
	if (!swapChain)
		return;

	// The first thing a Present call runs: the vtable slot, then any hook jumps written at that function's start.
	const auto* slot = reinterpret_cast<const void*>((*reinterpret_cast<std::uintptr_t**>(swapChain))[8]);
	const HMODULE ours = ModuleOfAddress(reinterpret_cast<const void*>(&SwapChainPresentComposeTop::thunk));
	const HMODULE first = ModuleOfAddress(FollowHookJumps(slot));
	const HMODULE dxgi = GetModuleHandleW(L"dxgi.dll");
	if (!first || first == ours || first == dxgi)
		return;      // our own hook runs first (or nothing else is hooked): ApplyHDR already comes before every overlay

	const std::string firstName = ModuleName(first);
	if (!IsOverlayUIModule(firstName)) {
		if (!composeTopSkipLogged) {
			composeTopSkipLogged = true;
			logger::info("[HDR] {}'s Present hook runs before ours; it is not a known overlay UI, so it is left as it is", firstName);
		}
		return;
	}

	stl::detour_vfunc<8, SwapChainPresentComposeTop>(swapChain);
	if (!SwapChainPresentComposeTop::func.address()) {
		composeTopFailed = true;
		logger::warn("[HDR] could not put the compose hook above {}'s Present hook; its menus may not show with HDR on", firstName);
		return;
	}
	composeTopInstalled = true;
	composeTopVTable = *reinterpret_cast<void**>(swapChain);
	logger::info("[HDR] {}'s Present hook runs before ours; HDR now composes first, so its menus draw on the finished frame",
		firstName);
}

void HDRDisplay::ComposeBeforeOverlays()
{
	composedEarly = false;
	const bool hdrReady = loaded && hdrDataCB && outputTexture && settings.enableHDR;
	if (!hdrReady || !UsesDeferredPresentComposite())
		return;      // HDR off, or the frame-generation path: our usual hook does everything, as before

	D3D11_VIEWPORT savedViewport{};
	UINT viewportCount = 1;
	globals::d3d::context->RSGetViewports(&viewportCount, &savedViewport);
	DrawImGuiForPresent(false, true);
	globals::menu->DrawOverlay();
	globals::d3d::context->RSSetViewports(1, &savedViewport);

	SyncFramebufferUIRedirect();
	ID3D11RenderTargetView* nullRTV = nullptr;
	globals::d3d::context->OMSetRenderTargets(1, &nullRTV, nullptr);
	ApplyHDR();
	composedEarly = true;
}

HRESULT HDRDisplay::HandleSwapChainPresent(
	IDXGISwapChain* swapChain,
	UINT syncInterval,
	UINT flags,
	const std::function<HRESULT(IDXGISwapChain*, UINT, UINT)>& presentChain)
{
	const bool frameGenActive = globals::features::upscaling.d3d12SwapChainActive;
	const bool hdrReady = loaded && hdrDataCB && outputTexture && settings.enableHDR;

	NotePresentPath(hdrReady, frameGenActive, composedEarly);  // F1544 logging only: one line per change, never per frame

	// hold.13: the top detour already drew ImGui and ran ApplyHDR, and the overlays above us drew onto that frame:
	// only present it now (the bottom hook is not suppressed), then reset the UI buffer as the deferred path does.
	if (composedEarly) {
		composedEarly = false;
		const HRESULT early = presentChain(swapChain, syncInterval, flags);
		ClearUIBuffer();
		if (loaded && settings.enableHDR && hdrDataCB && !hdrTexture)
			CreateHDRTextures();
		return early;
	}

	D3D11_VIEWPORT savedViewport{};
	UINT viewportCount = 1;
	globals::d3d::context->RSGetViewports(&viewportCount, &savedViewport);

	DrawImGuiForPresent(frameGenActive, hdrReady);
	globals::menu->DrawOverlay();
	globals::d3d::context->RSSetViewports(1, &savedViewport);

	const HRESULT result = RunPresentChainWithHDR(swapChain, syncInterval, flags, hdrReady, frameGenActive, presentChain);

	if (loaded && settings.enableHDR && hdrDataCB && !hdrTexture)
		CreateHDRTextures();

	return result;
}

void HDRDisplay::ClearUIBuffer()
{
	if (globals::features::upscaling.d3d12SwapChainActive)
		return;

	if (!uiTexture || !uiTexture->rtv)
		return;

	float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	globals::profiler->BeginPass("HDRDisplay::ClearUI");
	globals::d3d::context->ClearRenderTargetView(uiTexture->rtv.get(), clearColor);
	globals::profiler->EndPass();

	if (savedFramebufferRTV) {
		auto& data = globals::game::renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGET::kFRAMEBUFFER];
		data.RTV = savedFramebufferRTV;
		savedFramebufferRTV = nullptr;
	}
}

void HDRDisplay::ApplyHDR()
{
	ZoneScoped;
	TracyD3D11Zone(globals::state->tracyCtx, "HDR Processing");

	std::lock_guard<std::mutex> lock(settingsMutex);

	if (!hdrDataCB || !hdrTexture || !outputTexture) {
		NoteApplyHDROutcome(0, S_OK, nullptr, false);  // F1544 logging only
		return;
	}

	auto& upscaling = globals::features::upscaling;

	auto context = globals::d3d::context;
	auto state = globals::state;
	auto renderer = globals::game::renderer;

	UpdateHDRData();

	state->BeginPerfEvent("HDR Processing");

	bool hdrLogHadUI = false;  // F1544 logging only: whether a UI buffer went into this frame's composite

	{
		// When HDR is enabled, ISHDR wrote to hdrTexture (float16, values >1.0 preserved).
		// When SDR, ISHDR wrote to kFRAMEBUFFER (UNORM, tonemapped 0-1).
		auto& framebufferRT = renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGETS::kFRAMEBUFFER];

		// Scene SRV selection:
		// - HDR: hdrTexture has float16 scene values >1.0 preserved from ISHDR.
		// - SDR: kFRAMEBUFFER has the tonemapped 0-1 ISHDR output.
		ID3D11ShaderResourceView* sceneSRV =
			(settings.enableHDR && hdrTexture && hdrTexture->srv) ? hdrTexture->srv.get() :
																	framebufferRT.SRV;

		// Choose the correct UI buffer based on which path is active.
		ID3D11ShaderResourceView* uiSRV = nullptr;
		if (upscaling.d3d12SwapChainActive && upscaling.dx12SwapChain.uiBufferWrapped) {
			uiSRV = upscaling.dx12SwapChain.uiBufferWrapped->srv;
		} else if (uiTexture && uiTexture->srv) {
			uiSRV = uiTexture->srv.get();
		}

		if (!GetHDROutputCS()) {
			// Fallback: HDR shader files not present - copy kFRAMEBUFFER directly to output
			globals::profiler->BeginPass("HDRDisplay::BackBufferCopy");
			if (upscaling.d3d12SwapChainActive) {
				// SetUIBuffer keeps non-FG fallback UI in kFRAMEBUFFER; FG keeps using
				// uiBufferWrapped for FidelityFX UI composition.
				NoteApplyHDROutcome(1, S_OK, upscaling.dx12SwapChain.swapChainBufferWrapped->resource11, uiSRV != nullptr);  // F1544 logging only
				context->CopyResource(upscaling.dx12SwapChain.swapChainBufferWrapped->resource11, framebufferRT.texture);
			} else {
				ID3D11Texture2D* backBuffer = nullptr;
				HRESULT hr = globals::d3d::swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
				NoteApplyHDROutcome((SUCCEEDED(hr) && backBuffer) ? 2 : 3, hr, backBuffer, uiSRV != nullptr);  // F1544 logging only
				if (SUCCEEDED(hr) && backBuffer) {
					context->CopyResource(backBuffer, framebufferRT.texture);
					backBuffer->Release();
				}
			}
			globals::profiler->EndPass();

			RestoreCleanScene();
			state->EndPerfEvent();
			return;
		}

		auto* wrappedBackBuffer = upscaling.d3d12SwapChainActive ? upscaling.dx12SwapChain.swapChainBufferWrapped : nullptr;
		if (wrappedBackBuffer && wrappedBackBuffer->uav && wrappedBackBuffer->resource11) {
			D3D11_TEXTURE2D_DESC backBufferDesc{};
			wrappedBackBuffer->resource11->GetDesc(&backBufferDesc);
			const auto& outputDesc = outputTexture->desc;
			if (backBufferDesc.Width == outputDesc.Width && backBufferDesc.Height == outputDesc.Height && backBufferDesc.Format == outputDesc.Format) {
				NoteApplyHDROutcome(4, S_OK, wrappedBackBuffer->resource11, uiSRV != nullptr);  // F1544 logging only
				DispatchHDROutput(sceneSRV, uiSRV, wrappedBackBuffer->uav);
				RestoreCleanScene();
				state->EndPerfEvent();
				return;
			}
		}

		DispatchHDROutput(sceneSRV, uiSRV, outputTexture->uav.get());
		hdrLogHadUI = uiSRV != nullptr;  // F1544 logging only
	}

	globals::profiler->BeginPass("HDRDisplay::BackBufferCopy");
	if (upscaling.d3d12SwapChainActive) {
		if (upscaling.dx12SwapChain.swapChainBufferWrapped &&
			upscaling.dx12SwapChain.swapChainBufferWrapped->resource11 &&
			outputTexture && outputTexture->resource) {
			NoteApplyHDROutcome(5, S_OK, upscaling.dx12SwapChain.swapChainBufferWrapped->resource11, hdrLogHadUI);  // F1544 logging only
			context->CopyResource(upscaling.dx12SwapChain.swapChainBufferWrapped->resource11, outputTexture->resource.get());
		} else {
			NoteApplyHDROutcome(6, S_OK, nullptr, hdrLogHadUI);  // F1544 logging only
		}
	} else {
		ID3D11Texture2D* backBuffer = nullptr;
		HRESULT hr = globals::d3d::swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
		NoteApplyHDROutcome((SUCCEEDED(hr) && backBuffer) ? 7 : 8, hr, backBuffer, hdrLogHadUI);  // F1544 logging only
		if (SUCCEEDED(hr) && backBuffer) {
			context->CopyResource(backBuffer, outputTexture->resource.get());
			backBuffer->Release();
		}
	}
	globals::profiler->EndPass();

	RestoreCleanScene();
	state->EndPerfEvent();
}

void HDRDisplay::DispatchHDROutput(ID3D11ShaderResourceView* sceneSRV, ID3D11ShaderResourceView* uiSRV, ID3D11UnorderedAccessView* uav)
{
	auto context = globals::d3d::context;
	auto computeShader = GetHDROutputCS();
	if (!computeShader || !uav) {
		// F1544 (logging only): this early return was silent; logged once each time it starts happening.
		if (!logDispatchSkipped && TakeHDRLogLine(logChangeLines))
			logger::warn("[HDR log] DispatchHDROutput skipped at frame {}: HDROutputCS={}, UAV={}; nothing composed",
				HDRLogFrame(), computeShader != nullptr, uav != nullptr);
		logDispatchSkipped = true;
		return;
	}
	logDispatchSkipped = false;

	ID3D11ShaderResourceView* views[2] = { sceneSRV, uiSRV };
	context->CSSetShaderResources(0, ARRAYSIZE(views), views);

	ID3D11UnorderedAccessView* uavs[1] = { uav };
	context->CSSetUnorderedAccessViews(0, ARRAYSIZE(uavs), uavs, nullptr);

	ID3D11Buffer* cbs[1] = { hdrDataCB->CB() };
	context->CSSetConstantBuffers(0, ARRAYSIZE(cbs), cbs);

	context->CSSetShader(computeShader, nullptr, 0);

	auto dispatchCount = Util::GetScreenDispatchCount(false);
	globals::profiler->BeginPass("HDRDisplay::HDROutput");
	context->Dispatch(dispatchCount.x, dispatchCount.y, 1);
	globals::profiler->EndPass();

	views[0] = nullptr;
	views[1] = nullptr;
	context->CSSetShaderResources(0, ARRAYSIZE(views), views);

	uavs[0] = nullptr;
	context->CSSetUnorderedAccessViews(0, ARRAYSIZE(uavs), uavs, nullptr);

	cbs[0] = nullptr;
	context->CSSetConstantBuffers(0, ARRAYSIZE(cbs), cbs);

	context->CSSetShader(nullptr, nullptr, 0);
}

void HDRDisplay::SnapshotCleanScene()
{
	if (!hdrTexture || !hdrTexture->resource)
		return;

	const D3D11_TEXTURE2D_DESC& sceneDesc = hdrTexture->desc;

	// (Re)create on first use or when the scene texture changes.
	if (cleanSceneCapture) {
		const D3D11_TEXTURE2D_DESC& capDesc = cleanSceneCapture->desc;
		if (capDesc.Width != sceneDesc.Width || capDesc.Height != sceneDesc.Height || capDesc.Format != sceneDesc.Format) {
			cleanSceneCapture->srv = nullptr;
			cleanSceneCapture->resource = nullptr;
			delete cleanSceneCapture;
			cleanSceneCapture = nullptr;
		}
	}

	if (!cleanSceneCapture) {
		D3D11_TEXTURE2D_DESC capDesc = sceneDesc;
		capDesc.MipLevels = 1;
		capDesc.ArraySize = 1;
		capDesc.SampleDesc.Count = 1;
		capDesc.SampleDesc.Quality = 0;
		capDesc.Usage = D3D11_USAGE_DEFAULT;
		capDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		capDesc.CPUAccessFlags = 0;
		capDesc.MiscFlags = 0;

		cleanSceneCapture = new Texture2D(capDesc, "HDR::CleanSceneCapture");

		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
		srvDesc.Format = capDesc.Format;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MipLevels = 1;
		cleanSceneCapture->CreateSRV(srvDesc);
	}

	globals::profiler->BeginPass("HDRDisplay::CleanSceneSnapshot");
	globals::d3d::context->CopyResource(cleanSceneCapture->resource.get(), hdrTexture->resource.get());
	globals::profiler->EndPass();
	cleanSceneCaptureFrame = globals::state->frameCount;
}

void HDRDisplay::RestoreCleanScene()
{
	if (!IsCleanSceneCaptureFresh() || !hdrTexture || !hdrTexture->resource ||
		!cleanSceneCapture || !cleanSceneCapture->resource)
		return;

	globals::profiler->BeginPass("HDRDisplay::CleanSceneRestore");
	globals::d3d::context->CopyResource(hdrTexture->resource.get(), cleanSceneCapture->resource.get());
	globals::profiler->EndPass();
}

bool HDRDisplay::IsCleanSceneCaptureFresh() const
{
	return cleanSceneCapture && cleanSceneCapture->srv && cleanSceneCaptureFrame == globals::state->frameCount;
}

ID3D11Texture2D* HDRDisplay::ComposeCleanCapture(ID3D11ShaderResourceView* sceneSRV, bool sdrPreview)
{
	std::lock_guard<std::mutex> lock(settingsMutex);

	if (!settings.enableHDR || !sceneSRV || !hdrDataCB || !outputTexture || !outputTexture->uav || !outputTexture->resource)
		return nullptr;

	if (!GetHDROutputCS())
		return nullptr;

	// Null UI SRV (t1 samples as 0) leaves the scene alone: no UI, menu, or blur.
	HDRDataCB data = BuildHDRData();
	data.previewSDR = sdrPreview ? 1.f : 0.f;
	hdrDataCB->Update(data);

	DispatchHDROutput(sceneSRV, nullptr, outputTexture->uav.get());

	// Restore the canonical CB for the display composite this frame.
	UpdateHDRData();

	return outputTexture->resource.get();
}

void HDRDisplay::DestroyResources()
{
	if (hdrTexture) {
		hdrTexture->srv = nullptr;
		hdrTexture->uav = nullptr;
		hdrTexture->rtv = nullptr;
		hdrTexture->resource = nullptr;
		delete hdrTexture;
		hdrTexture = nullptr;
	}

	if (outputTexture) {
		outputTexture->srv = nullptr;
		outputTexture->uav = nullptr;
		outputTexture->resource = nullptr;
		delete outputTexture;
		outputTexture = nullptr;
	}

	if (uiTexture) {
		uiTexture->srv = nullptr;
		uiTexture->uav = nullptr;
		uiTexture->rtv = nullptr;
		uiTexture->resource = nullptr;
		delete uiTexture;
		uiTexture = nullptr;
	}

	if (cleanSceneCapture) {
		cleanSceneCapture->srv = nullptr;
		cleanSceneCapture->resource = nullptr;
		delete cleanSceneCapture;
		cleanSceneCapture = nullptr;
		cleanSceneCaptureFrame = UINT32_MAX;
	}

	if (hdrDataCB) {
		delete hdrDataCB;
		hdrDataCB = nullptr;
	}

	RestoreLDRRenderTargets();
}

void HDRDisplay::UpgradeLDRRenderTargets()
{
	auto renderer = globals::game::renderer;
	auto device = globals::d3d::device;

	static const RE::RENDER_TARGETS::RENDER_TARGET ldrTargets[] = {
		RE::RENDER_TARGETS::kLDR_DOWNSAMPLE0,
		RE::RENDER_TARGETS::kLDR_BLURSWAP,
		RE::RENDER_TARGETS::kBLURFULL_BUFFER,
		RE::RENDER_TARGETS::kIMAGESPACE_TEMP_COPY,
		RE::RENDER_TARGETS::kIMAGESPACE_TEMP_COPY2,
		RE::RENDER_TARGETS::kTEMPORAL_AA_UI_ACCUMULATION_1,
		RE::RENDER_TARGETS::kTEMPORAL_AA_UI_ACCUMULATION_2,
	};

	for (auto targetId : ldrTargets) {
		auto& rt = renderer->GetRuntimeData().renderTargets[targetId];
		if (!rt.texture)
			continue;

		D3D11_TEXTURE2D_DESC origDesc{};
		rt.texture->GetDesc(&origDesc);

		if (origDesc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT)
			continue;

		SavedRenderTarget saved;
		saved.texture = rt.texture;
		saved.RTV = rt.RTV;
		saved.SRV = rt.SRV;
		saved.UAV = rt.UAV;

		D3D11_TEXTURE2D_DESC newDesc = origDesc;
		newDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

		ID3D11Texture2D* newTexture = nullptr;
		if (const HRESULT texHr = device->CreateTexture2D(&newDesc, nullptr, &newTexture); FAILED(texHr)) {
			logger::warn("[HDR log] UpgradeLDRRenderTargets: CreateTexture2D for render target {} failed hr=0x{:08X}; it stays at format {}", static_cast<int>(targetId), static_cast<uint32_t>(texHr), static_cast<int>(origDesc.Format));  // F1544 logging only
			continue;
		}

		ID3D11RenderTargetView* newRTV = nullptr;
		D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
		rtvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
		rtvDesc.Texture2D.MipSlice = 0;
		if (const HRESULT rtvHr = device->CreateRenderTargetView(newTexture, &rtvDesc, &newRTV); FAILED(rtvHr)) {
			logger::warn("[HDR log] UpgradeLDRRenderTargets: CreateRenderTargetView for render target {} failed hr=0x{:08X}; not upgraded", static_cast<int>(targetId), static_cast<uint32_t>(rtvHr));  // F1544 logging only
			newTexture->Release();
			continue;
		}

		ID3D11ShaderResourceView* newSRV = nullptr;
		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
		srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MostDetailedMip = 0;
		srvDesc.Texture2D.MipLevels = 1;
		if (const HRESULT srvHr = device->CreateShaderResourceView(newTexture, &srvDesc, &newSRV); FAILED(srvHr)) {
			logger::warn("[HDR log] UpgradeLDRRenderTargets: CreateShaderResourceView for render target {} failed hr=0x{:08X}; not upgraded", static_cast<int>(targetId), static_cast<uint32_t>(srvHr));  // F1544 logging only
			newRTV->Release();
			newTexture->Release();
			continue;
		}

		ID3D11UnorderedAccessView* newUAV = nullptr;
		if (rt.UAV) {
			D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
			rt.UAV->GetDesc(&uavDesc);
			uavDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

			if (const HRESULT uavHr = device->CreateUnorderedAccessView(newTexture, &uavDesc, &newUAV); FAILED(uavHr)) {
				logger::warn("[HDR log] UpgradeLDRRenderTargets: CreateUnorderedAccessView for render target {} failed hr=0x{:08X}; not upgraded", static_cast<int>(targetId), static_cast<uint32_t>(uavHr));  // F1544 logging only
				newSRV->Release();
				newRTV->Release();
				newTexture->Release();
				continue;
			}
		}

		rt.texture = newTexture;
		rt.RTV = newRTV;
		rt.SRV = newSRV;
		rt.UAV = newUAV;

		savedLDRTargets.push_back({ targetId, saved });
		logger::info("[HDR] Upgraded render target {} to R16G16B16A16_FLOAT (was format {})", static_cast<int>(targetId), static_cast<int>(origDesc.Format));
	}
}

void HDRDisplay::RestoreLDRRenderTargets()
{
	auto renderer = globals::game::renderer;

	for (auto& [targetId, saved] : savedLDRTargets) {
		auto& rt = renderer->GetRuntimeData().renderTargets[targetId];

		if (rt.texture)
			rt.texture->Release();
		if (rt.RTV)
			rt.RTV->Release();
		if (rt.SRV)
			rt.SRV->Release();
		if (rt.UAV)
			rt.UAV->Release();

		rt.texture = saved.texture;
		rt.RTV = saved.RTV;
		rt.SRV = saved.SRV;
		rt.UAV = saved.UAV;
	}
	savedLDRTargets.clear();
}

void HDRDisplay::ClearShaderCache()
{
	patchedBlendStateCache.clear();
	if (hdrOutputCS) {
		hdrOutputCS->Release();
		hdrOutputCS = nullptr;
	}
	if (uiBrightnessCS) {
		uiBrightnessCS->Release();
		uiBrightnessCS = nullptr;
	}
}

ID3D11ComputeShader* HDRDisplay::GetHDROutputCS()
{
	if (!hdrOutputCS) {
		std::vector<std::pair<const char*, const char*>> defines;
		hdrOutputCS = static_cast<ID3D11ComputeShader*>(Util::CompileShader(L"Data\\Shaders\\HDRDisplay\\HDROutputCS.hlsl", defines, "cs_5_0"));
		if (!hdrOutputCS) {
			logger::error("HDR: Failed to compile HDROutputCS.hlsl");
		}
	}
	return hdrOutputCS;
}

ID3D11ComputeShader* HDRDisplay::GetUIBrightnessCS()
{
	if (!uiBrightnessCS) {
		std::vector<std::pair<const char*, const char*>> defines;
		uiBrightnessCS = static_cast<ID3D11ComputeShader*>(Util::CompileShader(L"Data\\Shaders\\HDRDisplay\\UIBrightnessCS.hlsl", defines, "cs_5_0"));
		if (!uiBrightnessCS) {
			logger::error("HDR: Failed to compile UIBrightnessCS.hlsl");
		}
	}
	return uiBrightnessCS;
}

void HDRDisplay::ScaleUIBrightnessForFG()
{
	ZoneScoped;
	TracyD3D11Zone(globals::state->tracyCtx, "UI Brightness Scale");

	auto& upscaling = globals::features::upscaling;
	// FG merges PQ UI from this pass; paused UI stays gamma for HDROutput.
	if (!IsFGCompositingThisFrame())
		return;

	if (!settings.enableHDR)
		return;

	if (!hdrDataCB || !upscaling.dx12SwapChain.uiBufferWrapped || !upscaling.dx12SwapChain.uiBufferWrapped->uav)
		return;

	auto context = globals::d3d::context;
	auto state = globals::state;

	state->BeginPerfEvent("UI Brightness Scale");

	UpdateHDRData();

	auto dispatchCount = Util::GetScreenDispatchCount(false);

	ID3D11UnorderedAccessView* uavs[1] = { upscaling.dx12SwapChain.uiBufferWrapped->uav };
	context->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);

	ID3D11Buffer* cbs[1] = { hdrDataCB->CB() };
	context->CSSetConstantBuffers(0, 1, cbs);

	auto computeShader = GetUIBrightnessCS();
	if (computeShader) {
		context->CSSetShader(computeShader, nullptr, 0);
		globals::profiler->BeginPass("HDRDisplay::UIBrightness");
		context->Dispatch(dispatchCount.x, dispatchCount.y, 1);
		globals::profiler->EndPass();
	}

	uavs[0] = nullptr;
	context->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
	cbs[0] = nullptr;
	context->CSSetConstantBuffers(0, 1, cbs);
	context->CSSetShader(nullptr, nullptr, 0);

	state->EndPerfEvent();
}

float HDRDisplay::GetDisplayMaxLuminance() const
{
	float maxLuminance = 1000.0f;

	winrt::com_ptr<IDXGIOutput> output;
	if (globals::d3d::swapChain && SUCCEEDED(globals::d3d::swapChain->GetContainingOutput(output.put()))) {
		winrt::com_ptr<IDXGIOutput6> output6;
		if (SUCCEEDED(output->QueryInterface(IID_PPV_ARGS(output6.put())))) {
			DXGI_OUTPUT_DESC1 desc1;
			if (SUCCEEDED(output6->GetDesc1(&desc1))) {
				maxLuminance = desc1.MaxLuminance;
				if (maxLuminance < 80.0f) {
					maxLuminance = 1000.0f;  // Fallback if display reports invalid value
				}
			}
		}
	}
	return maxLuminance;
}

float4 HDRDisplay::GetSharedDataHDR() const
{
	if (!loaded)
		return { 0.0f, 0.0f, 0.0f, 0.0f };

	auto* state = globals::state;
	const bool isMainOrLoading = state->IsMainOrLoadingMenuOpen();
	const bool inMenuOrPause = state->IsPausedOrMenuOpen(globals::game::ui);

	float menuSceneEncoding = kHdrMenuSceneGameplay;
	if (isMainOrLoading) {
		menuSceneEncoding = kHdrMenuSceneMainOrLoading;
	} else if (inMenuOrPause) {
		menuSceneEncoding = kHdrMenuScenePauseOrMap;
	}

	return {
		settings.enableHDR ? 1.0f : 0.0f,
		static_cast<float>(settings.hdrPaperWhite),
		static_cast<float>(settings.hdrPeakNits),
		menuSceneEncoding
	};
}

HDRDisplay::HDRDataCB HDRDisplay::BuildHDRData() const
{
	bool isMainOrLoadingMenu = globals::state->IsMainOrLoadingMenuOpen() || movieDrawnFrame == globals::state->frameCount;
	auto* ui = globals::game::ui;
	bool skipUIComposite = IsFGCompositingThisFrame();

	// Linear Lighting keeps the pipeline linear throughout.
	// Without it, ISHDR gamma-encodes its output even in HDR mode.
	const bool applyAutoHDR = globals::features::effects11.ReplacedTonemapperThisFrame();
	bool isSceneLinear = globals::features::linearLighting.IsLinearLightingActive() && !applyAutoHDR && !isMainOrLoadingMenu && !globals::state->IsFlatWorldMapOpen();

	float effectivePeakNits = static_cast<float>(applyAutoHDR ? std::min(settings.hdrPeakNits, kAutoHDRMaxNits) : settings.hdrPeakNits);

	HDRDataCB data{};
	data.enableHDR = settings.enableHDR ? 1.f : 0.f;
	data.paperWhite = static_cast<float>(settings.hdrPaperWhite);
	data.peakNits = effectivePeakNits;
	data.skipUIComposite = skipUIComposite ? 1.f : 0.f;
	data.uiBrightness = settings.hdrUIBrightness;
	data.isSceneLinear = isSceneLinear ? 1.f : 0.f;
	data.pad0 = isMainOrLoadingMenu ? 1.f : 0.f;
	// TweenMenu = pause UI. ScaleUIBrightnessForFG skips while GameIsPaused(), so HDROutputCS applies the same mid-alpha boost when compositing gamma UI.
	data.fgTweenMenuMidAlphaBoost = (ui && ui->IsMenuOpen(RE::TweenMenu::MENU_NAME)) ? 1.f : 0.f;
	data.previewSDR = 0.f;
	// Effects11 ENB presets are SDR; Jiaye SDR-only tonemappers opt in via Color Grading AutoHDR.
	data.applyAutoHDR = (applyAutoHDR || globals::features::postProcessing.WantsAutoHDR()) ? 1.f : 0.f;
	return data;
}

void HDRDisplay::UpdateHDRData() const
{
	if (!hdrDataCB)
		return;

	hdrDataCB->Update(BuildHDRData());
}

void HDRDisplay::UpdateSwapChainColorSpace() const
{
	auto& upscaling = globals::features::upscaling;

	// F1544 (logging only): every call below is the same as before; their HRESULTs are kept and logged, and the swap
	// chain's state is dumped after each colour space change (HDR switched on or off, settings load, resource setup).
	const char* reason = settings.enableHDR ? "colour space set for HDR ON" : "colour space set for HDR OFF";

	// For Frame Gen, update the D3D12 swap chain color space
	if (upscaling.d3d12SwapChainActive) {
		upscaling.dx12SwapChain.SetColorSpace(settings.enableHDR);
		logRequestedColorSpace = static_cast<int>(settings.enableHDR ? DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
		logColorSpaceResult = S_FALSE;  // its HRESULT is in the [DX12SwapChain] line just above
		// HDR metadata is not set - some monitors have issues with HDR10 static metadata.
		// DX12SwapChain handles color space only; metadata control is centralized here.
		if (upscaling.dx12SwapChain.swapChain) {
			logHDRMetadataResult = upscaling.dx12SwapChain.swapChain->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_NONE, 0, nullptr);
			if (FAILED(logHDRMetadataResult))
				logger::warn("[HDR log] D3D12 SetHDRMetaData(NONE) failed hr=0x{:08X}", static_cast<uint32_t>(logHDRMetadataResult));
		}
		LogSwapChainHDRState(reason);
		return;
	}

	IDXGISwapChain4* swapChain4 = nullptr;
	HRESULT queryHr = E_POINTER;

	if (globals::d3d::swapChain) {
		queryHr = globals::d3d::swapChain->QueryInterface(IID_PPV_ARGS(&swapChain4));
	}

	if (!swapChain4) {
		// F1544 (logging only): this return was silent, so the colour space was never set and nothing said so.
		logger::warn("[HDR log] UpdateSwapChainColorSpace: no IDXGISwapChain4 (swap chain {}, hr=0x{:08X}); colour space NOT set, enableHDR={}",
			globals::d3d::swapChain ? "present" : "not created yet", static_cast<uint32_t>(queryHr), settings.enableHDR);
		LogSwapChainHDRState(reason);
		return;
	}

	if (settings.enableHDR) {
		HRESULT hr = swapChain4->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
		logRequestedColorSpace = static_cast<int>(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
		logColorSpaceResult = hr;
		if (SUCCEEDED(hr)) {
			logger::info("[HDR] Set swap chain color space to HDR10 (PQ/BT.2020)");
			// Do NOT set HDR10 static metadata - it can cause issues on some monitors
			// The HGiG approach is to handle highlights compression in the shader instead.
			logHDRMetadataResult = swapChain4->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_NONE, 0, nullptr);
			if (FAILED(logHDRMetadataResult))
				logger::warn("[HDR log] SetHDRMetaData(NONE) failed hr=0x{:08X}", static_cast<uint32_t>(logHDRMetadataResult));
		} else {
			logger::warn("[HDR] Failed to set HDR10 color space (hr=0x{:08X})", static_cast<uint32_t>(hr));
		}
	} else {
		HRESULT hr = swapChain4->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
		logRequestedColorSpace = static_cast<int>(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
		logColorSpaceResult = hr;
		if (SUCCEEDED(hr)) {
			logger::info("[HDR] Set swap chain color space to SDR (sRGB)");
			logHDRMetadataResult = swapChain4->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_NONE, 0, nullptr);
			if (FAILED(logHDRMetadataResult))
				logger::warn("[HDR log] SetHDRMetaData(NONE) failed hr=0x{:08X}", static_cast<uint32_t>(logHDRMetadataResult));
		} else {
			logger::warn("[HDR] Failed to set SDR color space (hr=0x{:08X})", static_cast<uint32_t>(hr));
		}
	}

	swapChain4->Release();

	LogSwapChainHDRState(reason);
}

// ---- F1544 (app reports 323, 349: no UI with HDR on). LOGGING ONLY. Nothing below changes rendering. ----

void HDRDisplay::LogSwapChainHDRState(const char* a_reason) const
{
	auto& upscaling = globals::features::upscaling;
	logger::info("[HDR log] {} at frame {}: enableHDR={}, loaded={}, isHDRMonitor={}, isHDRCapableMonitor={}, swapChainSupportsHDR={}, presentFormat={} ({}), heldOffBySwapChain={}, frameGenD3D12={}, exclusiveFullscreenAtCreation={}",
		a_reason, HDRLogFrame(), settings.enableHDR, loaded, isHDRMonitor, isHDRCapableMonitor, swapChainSupportsHDR,
		static_cast<int>(presentFormat), FormatNameForLog(presentFormat), hdrHeldOffBySwapChain, upscaling.d3d12SwapChainActive, wasExclusiveFullscreen);
	logger::info("[HDR log]   colour space we asked for: {} (SetColorSpace1 hr=0x{:08X}{}); HDR metadata we set: none, DXGI_HDR_METADATA_TYPE_NONE on purpose (SetHDRMetaData hr=0x{:08X})",
		ColorSpaceNameForLog(logRequestedColorSpace), static_cast<uint32_t>(logColorSpaceResult),
		upscaling.d3d12SwapChainActive ? ", see the [DX12SwapChain] line" : "", static_cast<uint32_t>(logHDRMetadataResult));

	if (upscaling.d3d12SwapChainActive)
		LogOneSwapChainForHDR(upscaling.dx12SwapChain.swapChain, "presenting swap chain (D3D12, frame generation)");
	LogOneSwapChainForHDR(globals::d3d::swapChain,
		upscaling.d3d12SwapChainActive ? "game's D3D11 swap chain (not the one presenting)" : "presenting swap chain (D3D11)");
}

void HDRDisplay::NoteUITarget(int a_code, ID3D11RenderTargetView* a_rtv) const
{
	if (a_code == logUITargetCode && a_rtv == logUITargetRTV)
		return;
	logUITargetCode = a_code;
	logUITargetRTV = a_rtv;
	if (!TakeHDRLogLine(logChangeLines))
		return;

	static constexpr const char* kNames[] = {
		"D3D12 path: wrapped back buffer missing, UI target left as it was",
		"D3D12 path: UI buffer wanted but missing, UI target left as it was",
		"D3D12 path: UI redirected into the frame-gen UI buffer (uiBufferWrapped)",
		"D3D12 path: UI kept in kFRAMEBUFFER (HDR shader missing, fallback copy carries it)",
		"D3D12 path: UI drawn straight into the wrapped back buffer",
		"HDR off: UI drawn straight into kFRAMEBUFFER, no redirect",
		"HDR on but HDROutputCS missing: UI drawn into kFRAMEBUFFER, no redirect",
		"HDR on but UI texture / HDR CB / output texture missing: UI drawn into kFRAMEBUFFER, no redirect",
		"HDR on: UI (Scaleform menus) redirected into the HDR UI buffer, composited later by HDROutputCS",
	};
	const char* name = (a_code >= 0 && a_code < static_cast<int>(std::size(kNames))) ? kNames[a_code] : "unknown";
	auto& fb = globals::game::renderer->GetRuntimeData().renderTargets[RE::RENDER_TARGET::kFRAMEBUFFER];
	logger::info("[HDR log] UI target changed at frame {}: {} | UI drawn into: {} | game kFRAMEBUFFER texture: {}",
		HDRLogFrame(), name, RTVFormatForLog(a_rtv), ResourceFormatForLog(fb.texture));
}

void HDRDisplay::NoteApplyHDROutcome(int a_code, HRESULT a_hr, ID3D11Resource* a_target, bool a_hasUI) const
{
	if (a_code == logApplyHDRCode && a_hr == logApplyHDRResult)
		return;
	logApplyHDRCode = a_code;
	logApplyHDRResult = a_hr;
	if (!TakeHDRLogLine(logChangeLines))
		return;

	static constexpr const char* kNames[] = {
		"early return, nothing composed (HDR CB, hdrTexture or outputTexture missing)",
		"HDROutputCS missing: kFRAMEBUFFER copied over the D3D12 wrapped back buffer",
		"HDROutputCS missing: kFRAMEBUFFER copied over the D3D11 back buffer",
		"HDROutputCS missing and GetBuffer(0) failed: nothing copied",
		"scene + UI composed straight into the D3D12 wrapped back buffer",
		"scene + UI composed into outputTexture, then copied OVER the D3D12 wrapped back buffer",
		"scene + UI composed into outputTexture, but the D3D12 wrapped back buffer is missing: nothing copied",
		"scene + UI composed into outputTexture, then copied OVER the D3D11 back buffer",
		"scene + UI composed into outputTexture, but GetBuffer(0) failed: nothing copied",
	};
	const char* name = (a_code >= 0 && a_code < static_cast<int>(std::size(kNames))) ? kNames[a_code] : "unknown";
	const std::string line = std::format("[HDR log] ApplyHDR changed at frame {}: {} (hr=0x{:08X}) | UI buffer in the composite={} | target {} | outputTexture {} | hdrTexture {} | hdrDataCB={}",
		HDRLogFrame(), name, static_cast<uint32_t>(a_hr), a_hasUI, ResourceFormatForLog(a_target),
		outputTexture ? ResourceFormatForLog(outputTexture->resource.get()) : std::string("none"),
		hdrTexture ? ResourceFormatForLog(hdrTexture->resource.get()) : std::string("none"), hdrDataCB != nullptr);
	if (a_code == 0 || a_code == 3 || a_code == 6 || a_code == 8)
		logger::warn("{}", line);
	else
		logger::info("{}", line);
}

void HDRDisplay::NotePresentPath(bool a_hdrReady, bool a_frameGenActive, bool a_composedEarly) const
{
	const bool deferred = UsesDeferredPresentComposite();
	const bool uiBuffer = uiTexture && uiTexture->rtv;
	uint32_t mask = 0;
	const bool bits[] = { loaded, settings.enableHDR, hdrDataCB != nullptr, outputTexture != nullptr, hdrTexture != nullptr, uiBuffer,
		hdrOutputCS != nullptr, a_frameGenActive, deferred, a_composedEarly, composeTopInstalled, composeTopFailed, a_hdrReady };
	for (uint32_t i = 0; i < std::size(bits); i++) {
		if (bits[i])
			mask |= 1u << i;
	}
	if (mask == logPresentPathMask)
		return;
	logPresentPathMask = mask;
	if (!TakeHDRLogLine(logChangeLines))
		return;

	const char* path =
		a_composedEarly  ? "COMPOSE-TOP: HDR was composed in our top detour before the overlay Present hooks; this hook only presents" :
		!a_hdrReady      ? "HDR PASS OFF: no HDR composite; the UI stays in the game's frame buffer and is presented as it is" :
		a_frameGenActive ? "FRAME GEN (D3D12): ApplyHDR runs before the Present chain; frame generation composites the UI buffer" :
		deferred         ? "DEFERRED: the Present chain below our hook runs with the real Present held back, then ApplyHDR copies scene + UI OVER the whole back buffer, then the real Present" :
		                   "PRE-CHAIN: ApplyHDR copies scene + UI OVER the whole back buffer, then the Present chain runs";

	// Who runs first in Present (the same walk EnsureComposeBeforeOverlays makes), and which overlay UI DLLs are loaded.
	std::string firstName = "unknown (no swap chain)";
	bool firstIsOurs = false;
	if (auto* swapChain = globals::d3d::swapChain) {
		const auto* slot = reinterpret_cast<const void*>((*reinterpret_cast<std::uintptr_t**>(swapChain))[8]);
		const HMODULE first = ModuleOfAddress(FollowHookJumps(slot));
		firstName = ModuleName(first);
		firstIsOurs = first && first == ModuleOfAddress(reinterpret_cast<const void*>(&SwapChainPresentComposeTop::thunk));
	}

	logger::info("[HDR log] Present path changed at frame {}: {} | hdrReady={} enableHDR={} loaded={} hdrDataCB={} outputTexture={} hdrTexture={} uiBuffer={} HDROutputCS={} frameGenD3D12={} deferred={} composedEarly={} composeTopInstalled={} composeTopFailed={} | first Present code runs in {}{} | loaded: MageLight.dll={} PrismaUI.dll={} GameOverlayRenderer64.dll={}",
		HDRLogFrame(), path, a_hdrReady, settings.enableHDR, loaded, hdrDataCB != nullptr, outputTexture != nullptr, hdrTexture != nullptr,
		uiBuffer, hdrOutputCS != nullptr, a_frameGenActive, deferred, a_composedEarly, composeTopInstalled, composeTopFailed,
		firstName, firstIsOurs ? " (ours)" : "",
		GetModuleHandleW(L"MageLight.dll") != nullptr, GetModuleHandleW(L"PrismaUI.dll") != nullptr,
		GetModuleHandleW(L"GameOverlayRenderer64.dll") != nullptr);
}