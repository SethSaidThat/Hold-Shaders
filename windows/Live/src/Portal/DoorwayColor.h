#pragma once

#include "Render/Backend.h"
#include <d3dcompiler.h>
#include <fstream>
#include <wrl/client.h>

namespace Portal::DoorwayColor
{
	// Stock CS shades our offscreen view as menu geometry. Its non-HDR lighting
	// shader encodes the result for display, but our destination is still the
	// world buffer. Read the live flags in the same GPU buffers as CS. Their
	// layouts vary by release, so use the installed declarations, never offsets.
	inline std::string Read(const char* a_path)
	{
		std::ifstream input(a_path, std::ios::binary | std::ios::ate);
		if (!input || input.tellg() <= 0 || input.tellg() > 512 * 1024)
			return {};
		std::string text(static_cast<std::size_t>(input.tellg()), '\0');
		input.seekg(0);
		return input.read(text.data(), text.size()) ? text : std::string{};
	}

	inline bool splitShadowEncoding = false;
	inline bool bottled = false;
	inline bool openShaders = false;
	inline bool preExposed = false;
	inline bool communityV2 = false;

	// Open Shaders stores wind after the last shared value we use. Keep the
	// exact prefix through HDRData and the independent b6 layout. Only the
	// optional trailing snow block is conditional in this layout.
	inline bool OpenLayout(std::string& a_fields)
	{
		constexpr std::string_view hdr = "float4 HDRData;";
		constexpr std::string_view guard = "#if defined(SNOW_COVER) && (defined(PSHADER) || defined(COMPUTESHADER))";
		const auto sharedEnd = a_fields.find("};");
		const auto last = a_fields.find(hdr);
		const auto wind = a_fields.find("WindField::WindTuning");
		if (sharedEnd == std::string::npos || last >= wind || wind >= sharedEnd || a_fields.find('#') < sharedEnd)
			return false;
		a_fields.erase(last + hdr.size(), sharedEnd - last - hdr.size());
		for (auto declaration : { "struct SnowCoverSettings", "SnowCoverSettings snowCoverSettings;" }) {
			const auto first = a_fields.find('#');
			if (first == std::string::npos || a_fields.compare(first, guard.size(), guard) != 0)
				return false;
			const auto end = a_fields.find('#', first + guard.size());
			if (end == std::string::npos || a_fields.compare(end, 6, "#endif") != 0 ||
				a_fields.find(declaration, first) >= end)
				return false;
			// The snow settings are the last field. Their presence does not
			// move any other member, even when the feature isn't installed.
			a_fields.erase(end, 6);
			a_fields.erase(first, guard.size());
		}
		return a_fields.find('#') == std::string::npos;
	}

	inline std::string Definitions()
	{
		if (::Render::Backend::GameShaders() || ::Render::Backend::Current() != ::Render::Backend::Kind::kNone ||
			::Render::Backend::PatchMismatch())
			return {};
		const auto lighting = Read("Data/Shaders/Lighting.hlsl");
		const auto encode = lighting.find("psout.Diffuse.xyz = Color::LinearToSrgb(psout.Diffuse.xyz)");
		const auto line = lighting.rfind("!inWorld && !inReflection", encode);
		const auto ui = lighting.find("ColorManagement::WorkingToUI(psout.Diffuse.xyz)");
		const bool bottle = ui != std::string::npos && lighting.rfind("Permutation::RenderToUI", ui) != std::string::npos;
		if (!bottle && (encode == std::string::npos || line == std::string::npos))
			return {};

		const auto shared = Read("Data/Shaders/Common/SharedData.hlsli");
		const auto first = shared.find("cbuffer SharedData : register(b5)");
		const auto features = shared.find("cbuffer FeatureData : register(b6)", first);
		const auto end = shared.find("};", features);
		if (end == std::string::npos)
			return {};
		auto fields = shared.substr(first, end + 2 - first);
		const auto has = [&](const char* name) { return fields.find(name) != std::string::npos; };
		const bool open = !bottle && has("WindField::WindTuning") && has("float skyGammaOffset;") &&
			has("float fogGammaOffset;") && has("float fogAlphaGammaOffset;") && has("float fogIntensity;") &&
			lighting.find("Permutation::ExtraFlags::GammaRenderTarget") != std::string::npos;
		if ((open && !OpenLayout(fields)) || has("#") || !has("float4 HDRData;") || !has("LinearLightingSettings linearLightingSettings;"))
			return {};
		const bool encodesScene = lighting.find("PreExposure::EncodeScene(psout.Diffuse.rgb)") != std::string::npos;
		if (bottle && (!has("uint TonemapOwner;") || !has("float pointLightMult;") ||
			encodesScene != (has("float PreExposure;") && has("float RcpPreExposure;"))))
			return {};

		openShaders = open;
		bottled = bottle;
		preExposed = bottle && encodesScene;
		// CS 2 and Bottled share the working-colour and exposure interface.
		// Only select the CS post-processing path for its known feature layout.
		communityV2 = preExposed && has("ProceduralSunSettings proceduralSunSettings;") &&
			has("float diffuseWhiteReflectance;") && !has("SnowCoverSettings");
		splitShadowEncoding = !bottle && lighting.substr(line, encode - line).find("LightingFlags::DefShadow") != std::string::npos;
		std::string source = "namespace DoorCS {\n" + fields + "\n}\n#define DOOR_CS_COLOR 1\n";
		// Both working-colour renderers only encode menu draws. Live geometry is already in scene units.
		// Older builds have no frame exposure. Keep their store/recall pair neutral.
		if (preExposed)
			source += R"(
		float DoorExposure() {
			float s = DoorCS::PreExposure, inv = DoorCS::RcpPreExposure;
			return s > 0 && inv > 0 && abs(s * inv - 1) < 0.01 ? s : 1;
		}
		float3 DoorStore(float3 rgb) { return rgb / DoorExposure(); }
		float3 DoorRecall(float3 rgb) { return clamp(rgb * DoorExposure(), -65504., 65504.); }
		)";
		else
			source += R"(
		float3 DoorStore(float3 rgb) { return rgb; }
		float3 DoorRecall(float3 rgb) { return rgb; }
		)";
		// Post Processing can still own the scene after individual effects
		// have been switched off. Only use the fallback ID if the installed
		// layout declares it. Vanilla and Effects 11 keep their own response.
		if (communityV2 && shared.find("uint TonemapOwnerPostProcessingFallback = 3;") != std::string::npos)
			source += "#define DOOR_CS_POST_FALLBACK 3u\n";
		if (communityV2)
			source += R"(
		#define DOOR_CS_V2 1
		bool DoorPost() {
			float s = DoorCS::PreExposure, inv = DoorCS::RcpPreExposure;
			bool post = DoorCS::TonemapOwner == 1;
#ifdef DOOR_CS_POST_FALLBACK
			post = post || DoorCS::TonemapOwner == DOOR_CS_POST_FALLBACK;
#endif
			return post && s > 0 && inv > 0 && abs(s * inv - 1) < 0.01;
		}
		// Interior bloom extracts light before the display exposure is applied.
		// Keep diffuse white and darker detail intact. Roll brighter daylight
		// towards 1.5 scene units to limit the energy available for flares.
		float3 DoorDaylight(float3 rgb) {
			if (!DoorPost()) return rgb;
			float white = DoorCS::PreExposure;
			float peak = max(rgb.r, max(rgb.g, rgb.b));
			if (peak <= white) return rgb;
			float scale = white / peak;
			return rgb * (scale * (1. + (1. - scale) / (2. - scale)));
		}
		)";
		// An Open Shaders preview receives one extra display transfer in
		// SDR. Scene gamma is decoded later for the whole frame. Leave that
		// transfer intact, including when the room is saved for a later frame.
		if (open) {
			// Mirror the installed feature declarations. Only the snow settings
			// are read from this copy. Lighting stays on the live b5 and b6.
			std::string street = fields.substr(fields.find("};") + 2);
			const auto firstSlot = street.find("cbuffer FeatureData : register(b6)");
			if (firstSlot == std::string::npos)
				return {};
			street.replace(firstSlot, std::string_view("cbuffer FeatureData : register(b6)").size(), "cbuffer ExteriorData : register(b7)");
			source += "namespace StreetCS {\n" + street + "\n}\n";
			return source + R"(
		#define DOOR_OPEN_SNOW 1
		float3 DoorToWorld(float3 rgb) {
			bool encoded = DoorCS::linearLightingSettings.enableLinearLighting == 1 && DoorCS::HDRData.x == 0;
			return encoded ? pow(max(rgb, 0.), 2.2) : rgb;
		}
		float3 DoorAdjusted(float3 c, float offset) {
			return offset == 0. ? c : pow(abs(c), clamp(1. + offset, 0.1, 3.));
		}
		float3 DoorSky(float3 rgb) {
			return DoorAdjusted(rgb, DoorCS::csUtilitySettings.skyGammaOffset);
		}
		float3 DoorFog(float3 rgb, float3 fog, float alpha) {
			float exponent = clamp(1. + DoorCS::csUtilitySettings.fogAlphaGammaOffset, 0.1, 3.);
			float t = saturate(pow(saturate(alpha), exponent) * DoorCS::csUtilitySettings.fogIntensity);
			return lerp(rgb, DoorAdjusted(fog, DoorCS::csUtilitySettings.fogGammaOffset), t);
		}
		)";
		}
		if (bottle)
			return source + R"(
		float3 DoorToWorld(float3 rgb) { return rgb; }
		float3 DoorSky(float3 rgb) {
			uint owner = DoorCS::TonemapOwner;
			bool useLinear = owner == 1 || owner == 2 || (owner == 3 &&
				(DoorCS::linearLightingSettings.pointLightMult != 1 || DoorCS::linearLightingSettings.directionalLightMult != 1));
			float3 c = max(rgb, 0);
			return DoorRecall(useLinear ? lerp(c / 12.92, pow((c + 0.055) / 1.055, 2.4), step(0.04045, c)) : c);
		}
		float3 DoorFog(float3 rgb, float3 fog, float alpha) {
			return lerp(rgb, DoorSky(fog), alpha);
		}
		)";
		return source + R"(
		bool LinearDoor() {
			return DoorCS::linearLightingSettings.enableLinearLighting == 1 && DoorCS::HDRData.x == 0;
		}
		float3 DoorToWorld(float3 rgb) {
			return LinearDoor() ? pow(max(rgb, 0.0), 2.2) : rgb;
		}
		float3 DoorSky(float3 rgb) {
			// The composite will decode the entire picture, including the background.
			return LinearDoor() ? pow(abs(rgb), DoorCS::linearLightingSettings.skyGamma / 2.2) : rgb;
		}
		float3 DoorFog(float3 rgb, float3 fog, float alpha) {
			if (LinearDoor()) {
				fog = pow(abs(fog), DoorCS::linearLightingSettings.fogGamma);
				alpha = pow(abs(alpha), DoorCS::linearLightingSettings.fogAlphaGamma);
			}
			return lerp(rgb, fog, alpha);
		}
		)";
	}

	inline const std::string& ShaderSource()
	{
		static const auto source = Definitions();
		return source;
	}

	inline const char* CacheSuffix()
	{
		if (ShaderSource().empty())
			return "";
		if (openShaders)
			return "-os-room3";
		if (communityV2)
			return "-cs2-room3";
		return bottled ? (preExposed ? "-bs2-room3" : "-bs1-room3") : "-cs-room3";
	}

	// Leave the standard shader available for unknown layouts and native rendering.
	inline ID3DBlob* Compile(const char* a_source, const char* a_name, bool a_compute)
	{
		const auto& definitions = ShaderSource();
		if (definitions.empty() || (a_compute && !preExposed))
			return nullptr;
		const auto shader = definitions + a_source;
		Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
		if (FAILED(D3DCompile(shader.data(), shader.size(), a_name, nullptr, nullptr, a_compute ? "CS" : "PS",
				a_compute ? "cs_5_0" : "ps_5_0", 0, 0, &code, &errors))) {
			logger::warn("doorway: using standard {} shader ({})", a_name, errors ? static_cast<const char*>(errors->GetBufferPointer()) : "unknown layout");
			return nullptr;
		}
		logger::info("doorway: {} uses {} color settings", a_name, openShaders ? "Open Shaders" : communityV2 ? "Community Shaders 2" : bottled ? "Bottled Shaders" : "Community Shaders");
		return code.Detach();
	}

	inline ID3DBlob* Pixel(const char* a_source, const char* a_name)
	{
		return Compile(a_source, a_name, false);
	}
}
