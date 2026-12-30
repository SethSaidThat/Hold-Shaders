#include "RaceMenuProbe.h"

#include "Features/PostProcessing.h"
#include "Features/Upscaling.h"
#include "Globals.h"
#include "State.h"
#include "Util.h"

#include <DirectXPackedVector.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <format>
#include <limits>
#include <string>

namespace
{
	// Drawn frames between the menu's open event and the snapshot: about two seconds, so the new-game fade-in is over.
	// A one-off count that starts at the open event and ends at the snapshot or the close; never a repeating check.
	constexpr unsigned kFramesAfterOpen = 120;
	constexpr auto kHeadBone = "NPC Head [Head]";

	std::atomic<bool> pending{ false };
	std::atomic<unsigned> framesSeen{ 0 };
	unsigned lastFrame = ~0u;

	// hold.34 (F3642): the first drawn frame of a new game and one about a second later, then never again until the next new game.
	constexpr unsigned kNewGameLaterFrame = 60;
	std::atomic<bool> newGamePending{ false };
	std::atomic<unsigned> newGameFrames{ 0 };
	unsigned stageFrame = ~0u;  // the frame whose stages are being logged

	struct MenuSink final : RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (a_event && a_event->menuName == RE::RaceSexMenu::MENU_NAME) {
				if (a_event->opening) {
					framesSeen = 0;
					pending = true;
				} else if (pending.exchange(false)) {
					logger::info("[RaceMenu probe] RaceSex Menu closed after {} drawn frames, before the snapshot", framesSeen.load());
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	std::string Vec(const RE::NiPoint3& a_p) { return std::format("({:.1f}, {:.1f}, {:.1f})", a_p.x, a_p.y, a_p.z); }

	std::string NodeName(const RE::NiAVObject* a_node)
	{
		if (!a_node)
			return "(none)";
		const char* name = a_node->name.c_str();
		return name && *name ? name : "(unnamed)";
	}

	std::string ParentChain(const RE::NiAVObject* a_node)
	{
		std::string chain;
		unsigned depth = 0;
		for (auto* node = a_node; node && depth < 48; node = node->parent, ++depth) {
			if (!chain.empty())
				chain += " < ";
			chain += NodeName(node);
		}
		return chain.empty() ? "(none)" : chain;
	}

	/** @brief Copies mip 0 of a texture to a CPU-readable copy and maps it (waits for the GPU once). */
	struct Readback
	{
		winrt::com_ptr<ID3D11Texture2D> staging;
		D3D11_MAPPED_SUBRESOURCE mapped{};
		bool ok = false;

		Readback(ID3D11Texture2D* a_source)
		{
			if (!a_source)
				return;
			D3D11_TEXTURE2D_DESC desc{};
			a_source->GetDesc(&desc);
			if (desc.SampleDesc.Count > 1)
				return;
			desc.MipLevels = desc.ArraySize = 1;
			desc.Usage = D3D11_USAGE_STAGING;
			desc.BindFlags = 0;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			desc.MiscFlags = 0;
			if (FAILED(globals::d3d::device->CreateTexture2D(&desc, nullptr, staging.put())))
				return;
			auto* context = globals::d3d::context;
			context->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, a_source, 0, nullptr);
			ok = SUCCEEDED(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
		}
		~Readback()
		{
			if (ok)
				globals::d3d::context->Unmap(staging.get(), 0);
		}
	};

	struct PixelCount
	{
		uint64_t pixels = 0, nan = 0, inf = 0, negative = 0, finite = 0, black = 0;
		double luminanceSum = 0;
		float maxChannel = 0;
		bool read = false;
		std::string note;
	};

	// Half floats and the 11/10-bit floats share the layout: all exponent bits set is Inf (mantissa 0) or NaN.
	enum class Special
	{
		None,
		Inf,
		NaN
	};
	Special Classify(uint32_t a_bits, uint32_t a_exponentMask, uint32_t a_mantissaMask)
	{
		if ((a_bits & a_exponentMask) != a_exponentMask)
			return Special::None;
		return (a_bits & a_mantissaMask) ? Special::NaN : Special::Inf;
	}

	float Uf11ToFloat(uint32_t a_bits, unsigned a_mantissaBits)
	{
		const uint32_t mantissa = a_bits & ((1u << a_mantissaBits) - 1);
		const uint32_t exponent = (a_bits >> a_mantissaBits) & 31;
		if (exponent == 0)
			return std::ldexp(float(mantissa), -14 - int(a_mantissaBits));
		return std::ldexp(1.0f + float(mantissa) / float(1u << a_mantissaBits), int(exponent) - 15);
	}

	PixelCount CountHDR(ID3D11Texture2D* a_texture, ID3D11ShaderResourceView* a_srv, UINT a_width = 0, UINT a_height = 0)
	{
		PixelCount count;
		if (!a_texture) {
			count.note = "no HDR target";
			return count;
		}
		D3D11_TEXTURE2D_DESC desc{};
		a_texture->GetDesc(&desc);
		DXGI_FORMAT format = desc.Format;
		if (a_srv) {
			D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
			a_srv->GetDesc(&srvDesc);
			if (srvDesc.Format != DXGI_FORMAT_UNKNOWN)
				format = srvDesc.Format;
		}
		if (format == DXGI_FORMAT_R16G16B16A16_TYPELESS)
			format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		if (format == DXGI_FORMAT_R32G32B32A32_TYPELESS)
			format = DXGI_FORMAT_R32G32B32A32_FLOAT;
		count.note = std::format("{}x{} format {}", desc.Width, desc.Height, static_cast<int>(format));
		if (format != DXGI_FORMAT_R16G16B16A16_FLOAT && format != DXGI_FORMAT_R32G32B32A32_FLOAT && format != DXGI_FORMAT_R11G11B10_FLOAT && format != DXGI_FORMAT_R16G16_FLOAT) {
			count.note += " (not a float format: no NaN/Inf can be stored)";
			return count;
		}
		Readback readback(a_texture);
		if (!readback.ok) {
			count.note += desc.SampleDesc.Count > 1 ? " (multisampled, not read)" : " (could not be read)";
			return count;
		}
		const auto add = [&](float r, float g, float b, Special special) {
			++count.pixels;
			if (special == Special::NaN) {
				++count.nan;
				return;
			}
			if (special == Special::Inf) {
				++count.inf;
				return;
			}
			if (r < 0 || g < 0 || b < 0)
				++count.negative;
			++count.finite;
			if (r == 0 && g == 0 && b == 0)
				++count.black;
			count.maxChannel = std::max({ count.maxChannel, r, g, b });
			count.luminanceSum += 0.2126 * r + 0.7152 * g + 0.0722 * b;
		};
		const UINT width = a_width ? std::min(a_width, desc.Width) : desc.Width;
		const UINT height = a_height ? std::min(a_height, desc.Height) : desc.Height;
		for (UINT y = 0; y < height; ++y) {
			const auto* row = static_cast<const uint8_t*>(readback.mapped.pData) + size_t(y) * readback.mapped.RowPitch;
			for (UINT x = 0; x < width; ++x) {
				if (format == DXGI_FORMAT_R16G16B16A16_FLOAT) {
					const auto* h = reinterpret_cast<const uint16_t*>(row) + size_t(x) * 4;
					Special special = Special::None;
					for (int c = 0; c < 3 && special != Special::NaN; ++c) {
						const auto s = Classify(h[c], 0x7C00, 0x03FF);
						if (s != Special::None)
							special = s;
					}
					add(DirectX::PackedVector::XMConvertHalfToFloat(h[0]), DirectX::PackedVector::XMConvertHalfToFloat(h[1]), DirectX::PackedVector::XMConvertHalfToFloat(h[2]), special);
				} else if (format == DXGI_FORMAT_R16G16_FLOAT) {
					const auto* h = reinterpret_cast<const uint16_t*>(row) + size_t(x) * 2;
					const auto s0 = Classify(h[0], 0x7C00, 0x03FF), s1 = Classify(h[1], 0x7C00, 0x03FF);
					add(std::abs(DirectX::PackedVector::XMConvertHalfToFloat(h[0])), std::abs(DirectX::PackedVector::XMConvertHalfToFloat(h[1])), 0.0f,
						s0 == Special::NaN || s1 == Special::NaN ? Special::NaN : s0 != Special::None ? s0 : s1);
				} else if (format == DXGI_FORMAT_R32G32B32A32_FLOAT) {
					const auto* f = reinterpret_cast<const float*>(row) + size_t(x) * 4;
					Special special = Special::None;
					for (int c = 0; c < 3; ++c) {
						if (std::isnan(f[c]))
							special = Special::NaN;
						else if (std::isinf(f[c]) && special == Special::None)
							special = Special::Inf;
					}
					add(f[0], f[1], f[2], special);
				} else {
					const uint32_t v = reinterpret_cast<const uint32_t*>(row)[x];
					const uint32_t r = v & 0x7FF, g = (v >> 11) & 0x7FF, b = (v >> 22) & 0x3FF;
					Special special = Special::None;
					for (const auto s : { Classify(r, 0x7C0, 0x3F), Classify(g, 0x7C0, 0x3F), Classify(b, 0x3E0, 0x1F) }) {
						if (s == Special::NaN)
							special = s;
						else if (s == Special::Inf && special == Special::None)
							special = s;
					}
					add(Uf11ToFloat(r, 6), Uf11ToFloat(g, 6), Uf11ToFloat(b, 5), special);
				}
			}
		}
		count.read = true;
		return count;
	}

	void Snapshot(PostProcessing& a_pp, ID3D11Texture2D* a_hdr, ID3D11ShaderResourceView* a_hdrSRV)
	{
		const unsigned frame = globals::state->frameCount;
		logger::info("[RaceMenu probe] RaceSex Menu snapshot, {} drawn frames after it opened (frame {})", framesSeen.load(), frame);

		// The focus node, found the way Depth of Field and Physical Lens find it (CinematicCamera FocusResolver)
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto& resolver = a_pp.GetCinematicCamera().focusResolver;
		if (!player) {
			logger::info("[RaceMenu probe] no player");
		} else {
			auto* focusNode = player->GetNodeByName(kHeadBone);
			auto* current = player->Get3D();
			auto* third = player->Get3D(false);
			auto* first = player->Get3D(true);
			auto* thirdHead = third ? third->GetObjectByName(kHeadBone) : nullptr;
			auto* firstHead = first ? first->GetObjectByName(kHeadBone) : nullptr;
			const RE::NiPoint3 focusPosition = resolver.GetReferenceFocusPosition(player);
			logger::info("[RaceMenu probe] focus node: {} | parent chain: {}", focusNode ? NodeName(focusNode) : std::string("(none: the reference position is used)"), ParentChain(focusNode));
			logger::info("[RaceMenu probe] focus position {} | player reference {} | current 3D is {}", Vec(focusPosition), Vec(player->GetPosition()),
				!current ? "none" : current == third ? "third-person" : current == first ? "first-person" : "other");
			if (thirdHead)
				logger::info("[RaceMenu probe] third-person head bone {} ({} away from the focus position), same node as the focus node: {}", Vec(thirdHead->world.translate),
					focusPosition.GetDistance(thirdHead->world.translate), thirdHead == focusNode ? "yes" : "no");
			else
				logger::info("[RaceMenu probe] third-person head bone: none");
			if (firstHead)
				logger::info("[RaceMenu probe] first-person head bone {} ({} away from the focus position), same node as the focus node: {}", Vec(firstHead->world.translate),
					focusPosition.GetDistance(firstHead->world.translate), firstHead == focusNode ? "yes" : "no");

			auto* camera = RE::Main::WorldRootCamera();
			auto* playerCamera = RE::PlayerCamera::GetSingleton();
			const int cameraState = playerCamera && playerCamera->currentState ? static_cast<int>(playerCamera->currentState->id) : -1;
			if (camera) {
				float sx = 0, sy = 0, sz = 0;
				const bool onScreen = camera->WorldPtToScreenPt3(focusPosition, sx, sy, sz, 1e-5f);
				logger::info("[RaceMenu probe] camera {} (state {}) | raw screen point ({:.4f}, {:.4f}, {:.4f}), projected: {}", Vec(camera->world.translate), cameraState, sx, sy, sz, onScreen ? "yes" : "no");
			} else {
				logger::info("[RaceMenu probe] no world camera (state {})", cameraState);
			}
			float2 focusCoord{ 0.5f, 0.5f };
			const bool resolved = resolver.GetReferenceFocusCoord(player, focusCoord);
			const float distance = resolver.GetDistanceToReference(player);
			logger::info("[RaceMenu probe] autofocus resolved: {} | focus point ({:.4f}, {:.4f}) | focus distance {:.1f} units = {:.3f} m", resolved ? "yes" : "no (manual distance used)",
				focusCoord.x, focusCoord.y, distance, Util::Units::GameUnitsToMeters(distance));
		}

		// What Depth of Field did with it
		if (auto* dof = a_pp.GetPipelineFeature<DoF>(PostProcessing::FeaturePipelineIndex::DoF)) {
			const auto& f = dof->raceMenuFocus;
			logger::info("[RaceMenu probe] Depth of Field active: {} | settings AutoFocus {}, Target Focus {} | its RaceMenu focus ran {} frames ago: autofocus {}, point ({:.4f}, {:.4f}), manual plane {:.5f} km, focal length {:.1f} mm",
				dof->IsActive() ? "yes" : "no", dof->settings.AutoFocus, dof->settings.targetFocus, f.frame == ~0u ? -1 : static_cast<int>(frame - f.frame), f.autoFocus, f.focusCoord.x, f.focusCoord.y, f.manualFocusKM, f.focalLength);
			if (dof->texFocus && dof->focusFrame != ~0u) {
				Readback focus(dof->texFocus->resource.get());
				if (focus.ok) {
					const float km = *static_cast<const float*>(focus.mapped.pData);
					logger::info("[RaceMenu probe] Depth of Field GPU focus (frame {}): {:.5f} km = {:.3f} m, finite: {}", dof->focusFrame, km, km * 1000.0f, std::isfinite(km) ? "yes" : "NO");
				}
			}
		}
		if (const auto* cam = a_pp.GetActivePhysicalCameraState())
			logger::info("[RaceMenu probe] Cinematic Camera on: focus mode {}, manual distance {:.2f} m, EV100 {:.2f}, ISO {:.0f}", static_cast<int>(cam->Mode), cam->ManualDistanceM, cam->EV100, cam->ISO);
		if (auto* lens = a_pp.GetPipelineFeature<PhysicalLens>(PostProcessing::FeaturePipelineIndex::PhysicalLens))
			logger::info("[RaceMenu probe] Physical Lens active: {}", lens->IsActive() ? "yes" : "no");

		// Auto exposure
		if (auto* exposure = a_pp.GetPipelineFeature<HistogramAutoExposure>(PostProcessing::FeaturePipelineIndex::AutoExposure)) {
			const auto parameters = exposure->GetExposureParameters();
			float adapted = std::numeric_limits<float>::quiet_NaN();
			bool adaptedRead = false;
			if (exposure->adaptationSB && exposure->adaptationStagingBuffer && !exposure->resetAdaptation) {
				winrt::com_ptr<ID3D11Resource> source;
				exposure->adaptationSB->SRV()->GetResource(source.put());
				auto* context = globals::d3d::context;
				context->CopyResource(exposure->adaptationStagingBuffer.get(), source.get());
				D3D11_MAPPED_SUBRESOURCE mapped{};
				if (SUCCEEDED(context->Map(exposure->adaptationStagingBuffer.get(), 0, D3D11_MAP_READ, 0, &mapped))) {
					adapted = *static_cast<const float*>(mapped.pData);
					adaptedRead = true;
					context->Unmap(exposure->adaptationStagingBuffer.get(), 0);
				}
			}
			logger::info("[RaceMenu probe] auto exposure active: {} | adapted luminance {} | pre-exposure luminance {:.5f} | compensation {:.2f} EV | exposure at ISO 100 {:.4f} | target {:.3f} | range {:.5f} to {:.5f}",
				exposure->IsActive() ? "yes" : "no", adaptedRead ? std::format("{:.5f}", adapted) : std::string("not read"), exposure->preExposureLuminance, parameters.CompensationEV,
				parameters.ExposureAtISO100, parameters.ExposureTarget, parameters.LuminanceRange.x, parameters.LuminanceRange.y);
		}

		// The HDR scene frame
		const auto count = CountHDR(a_hdr, a_hdrSRV);
		if (count.read)
			logger::info("[RaceMenu probe] HDR frame {}: {} pixels, NaN {}, Inf {}, negative {}, brightest channel {:.3f}, mean luminance {:.5f}", count.note, count.pixels, count.nan, count.inf,
				count.negative, count.maxChannel, count.finite ? count.luminanceSum / double(count.finite) : 0.0);
		else
			logger::info("[RaceMenu probe] HDR frame not counted: {}", count.note);
	}
}

namespace RaceMenuProbe
{
	void Register()
	{
		static MenuSink sink;
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(&sink);
			logger::info("[RaceMenu probe] registered: one snapshot each time the RaceSex Menu opens");
		}
	}

	void OnNewGame(bool a_started)
	{
		newGameFrames = 0;
		newGamePending = a_started;
	}

	void OnStage(const char* a_stage, bool a_first, bool a_renderSize)
	{
		const unsigned frame = globals::state->frameCount;
		if (a_first) {
			stageFrame = ~0u;
			const char* why = nullptr;
			if (newGamePending.load(std::memory_order_relaxed) && !globals::state->IsMainOrLoadingMenuOpen()) {
				const unsigned seen = ++newGameFrames;
				if (seen == 1 || seen == kNewGameLaterFrame)
					why = seen == 1 ? "a new game's first drawn frame" : "a new game, about a second later";
				if (seen >= kNewGameLaterFrame)
					newGamePending = false;
			}
			// The frame OnSceneFrame takes its snapshot in: its stages come first
			if (pending.load(std::memory_order_relaxed) && framesSeen.load() + 1 >= kFramesAfterOpen && globals::game::ui && globals::game::ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME))
				why = "character creation";
			if (!why)
				return;
			stageFrame = frame;
			const auto& upscaling = globals::features::upscaling;
			const auto size = Util::ConvertToDynamic(float2{ float(globals::game::graphicsState->screenWidth), float(globals::game::graphicsState->screenHeight) });
			logger::info("[Frame stages] {} (frame {}): upscaling method {}, quality {}, drawn at {}x{} of {}x{} | pre-exposure {:g} | history reset {} | NVIDIA Smooth Motion (NvPresent64.dll) loaded: {}", why, frame,
				static_cast<int>(upscaling.GetUpscaleMethod()), upscaling.settings.qualityMode, static_cast<int>(size.x), static_cast<int>(size.y), globals::game::graphicsState->screenWidth,
				globals::game::graphicsState->screenHeight, globals::state->preExposure, globals::state->ShouldResetHistory() ? "yes" : "no", GetModuleHandleW(L"NvPresent64.dll") ? "yes" : "no");
		}
		if (stageFrame != frame)
			return;
		try {
			const auto& targets = globals::game::renderer->GetRuntimeData().renderTargets;
			UINT width = 0, height = 0;
			if (a_renderSize) {
				const auto size = Util::ConvertToDynamic(float2{ float(globals::game::graphicsState->screenWidth), float(globals::game::graphicsState->screenHeight) });
				width = static_cast<UINT>(size.x);
				height = static_cast<UINT>(size.y);
			}
			const auto line = [&](const char* a_what, ID3D11Texture2D* a_texture, ID3D11ShaderResourceView* a_srv) {
				const auto c = CountHDR(a_texture, a_srv, width, height);
				if (c.read)
					logger::info("[Frame stages] {}: {} of {}: {} pixels, fully zero {}, NaN {}, Inf {}, negative {}, brightest {:g}, mean {:g}", a_stage, a_what, c.note, c.pixels, c.black, c.nan, c.inf, c.negative,
						c.maxChannel, c.finite ? c.luminanceSum / double(c.finite) : 0.0);
				else
					logger::info("[Frame stages] {}: {} not counted: {}", a_stage, a_what, c.note);
			};
			const auto& main = targets[RE::RENDER_TARGETS::kMAIN];
			line("colour", main.texture, main.SRV);
			if (a_first) {
				const auto& motion = targets[RE::RENDER_TARGETS::kMOTION_VECTOR];
				line("motion", motion.texture, motion.SRV);
			} else if (const auto& upscaling = globals::features::upscaling; !a_renderSize && upscaling.GetUpscaleMethod() == Upscaling::UpscaleMethod::kDLSS) {
				// What DLSS was given and what it wrote, before sharpening copied it over the scene
				if (upscaling.sharpenerTexture)
					line("DLSS output", upscaling.sharpenerTexture->resource.get(), upscaling.sharpenerTexture->srv.get());
				if (upscaling.motionVectorCopyTexture)
					line("motion given to DLSS", upscaling.motionVectorCopyTexture->resource.get(), upscaling.motionVectorCopyTexture->srv.get());
			}
		} catch (const std::exception& e) {
			logger::warn("[Frame stages] failed: {}", e.what());
		} catch (...) {
			logger::warn("[Frame stages] failed");
		}
	}

	void OnSceneFrame(PostProcessing& a_postProcessing, ID3D11Texture2D* a_hdr, ID3D11ShaderResourceView* a_hdrSRV)
	{
		if (!pending.load(std::memory_order_relaxed))
			return;
		const unsigned frame = globals::state->frameCount;
		if (frame == lastFrame)
			return;
		lastFrame = frame;
		if (!globals::game::ui || !globals::game::ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME))
			return;
		if (++framesSeen < kFramesAfterOpen)
			return;
		if (!pending.exchange(false))
			return;
		try {
			Snapshot(a_postProcessing, a_hdr, a_hdrSRV);
		} catch (const std::exception& e) {
			logger::warn("[RaceMenu probe] snapshot failed: {}", e.what());
		} catch (...) {
			logger::warn("[RaceMenu probe] snapshot failed");
		}
	}
}
