// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>

#include "Portal/StreetWeather.h"
#include "Portal/StreetHeights.h"

namespace Portal::StreetSky
{
	constexpr unsigned layers = 4;
	// A save opened indoors can have a valid street and no streamed terrain.
	// Use the linked world's maximum-height grid until the native land is ready.
	// Store only numbers. A reload never keeps a scene object or cell alive.
	struct alignas(16) Horizon
	{
		static constexpr int directions = 768;
		float elevation[directions][4]{};
		float origin[4]{};
	};
	inline const Horizon* Profile(RE::TESObjectCELL* cell, const RE::NiPoint3& eye, bool prepare = false)
	{
		auto* world = cell ? cell->GetRuntimeData().worldSpace : nullptr;
		if (!world)
			return nullptr;
		if (auto* manager = world->GetTerrainManager(); manager && manager->worldSpace)
			world = manager->worldSpace;
		const bool hasHeights = world->HasMaxHeightData();
		if (!std::isfinite(eye.x) || !std::isfinite(eye.y) || !std::isfinite(eye.z) || std::abs(eye.x) > 1.e7f || std::abs(eye.y) > 1.e7f)
			return nullptr;

		static thread_local struct Field
		{
			static constexpr int side() { return 130; }
			float heights[130][130]{};
			float pending[130][130]{};
			StreetHeights::Reader reader;
			RE::FormID worldID = 0;
			int x = 0, y = 0;
			bool valid = false;
			Horizon sky;
		} field;
		constexpr float spacing = 2048.f;
		const int x = static_cast<int>(std::floor(eye.x / spacing));
		const int y = static_cast<int>(std::floor(eye.y / spacing));
		bool rebuild = false;
		if (field.worldID != world->GetFormID() || std::abs(x - field.x) > 2 || std::abs(y - field.y) > 2) {
			field.worldID = world->GetFormID();
			field.x = x;
			field.y = y;
			field.reader = {};
			field.valid = false;
			field.sky.origin[3] = 0;
			for (auto& row : field.pending)
				std::fill_n(row, field.side(), -32000.f);
		}
		if (!field.reader.done) {
			field.reader.Step(world,field.x,field.y,field.pending);
			if (field.reader.done || (!prepare && !field.valid)) {
				unsigned samples = 0;
				for (int i = 0; i < field.side(); ++i) {
					for (int j = 0; j < field.side(); ++j) {
						float z = field.reader.done ? field.pending[i][j] : -32000.f;
						if (z <= -32000.f && hasHeights) {
							float ceiling = 0;
							if (world->GetMaxHeightAt({ (i + field.x - 64.5f) * spacing,
								(j + field.y - 64.5f) * spacing, 0 }, ceiling) &&
							    std::isfinite(ceiling) && ceiling > -30000.f && ceiling < 64000.f)
								z = ceiling - 1536.f;
						}
						if (z > -32000.f) ++samples;
						field.heights[i][j] = z;
					}
				}
				field.valid = samples > 16;
				field.sky.origin[3] = 0;
				rebuild = true;
				static thread_local unsigned traces = 0;
				if (field.reader.done && traces++ < 4)
					logger::info("portal: outdoor height grid {:08X} points={} terrain={} longest batch={:.2f}ms",
						field.worldID, samples, field.reader.filled, field.reader.longest);
			}
		}
		if (!field.valid || prepare)
			return nullptr;
		auto& line = field.sky;
		const auto* o = line.origin;
		if (!rebuild && o[3] && std::abs(eye.x-o[0]) < 16 && std::abs(eye.y-o[1]) < 16 && std::abs(eye.z-o[2]) < 12)
			return &line;
		line.origin[0] = eye.x;
		line.origin[1] = eye.y;
		line.origin[2] = eye.z;
		line.origin[3] = 1.f;
		// Project four ranges independently. Nearby spurs can cover the foot
		// of a distant peak without cutting off its summit. Rotation is free.
		const float cx = eye.x/spacing - field.x + 64.5f;
		const float cy = eye.y/spacing - field.y + 64.5f;
		for (int n = 0; n < Horizon::directions; ++n) {
			const float angle = 6.28318530718f * n / Horizon::directions;
			const float dx = std::cos(angle), dy = std::sin(angle);
			auto& slopes = line.elevation[n];
			std::fill_n(slopes, 4, -.32f);
			for (int step = 12; step <= 120; ++step) {
				const float r = .5f * step;
				const float fx = cx + r*dx, fy = cy + r*dy;
				const int i = static_cast<int>(fx), j = static_cast<int>(fy);
				const auto& a = field.heights[i];
				const auto& b = field.heights[i+1];
				const float h = std::lerp(std::lerp(a[j], b[j], fx-i), std::lerp(a[j+1], b[j+1], fx-i), fy-j);
				const auto band = step < 29 ? 0 : step < 46 ? 1 : step < 73 ? 2 : 3;
				slopes[band] = std::max(slopes[band], (h - eye.z) / (r*spacing));
			}
		}
		return &line;
	}

	struct alignas(16) Sheet
	{
		float tint[4]{};
		float motion[4]{};
	};
	struct alignas(16) Parameters
	{
		float cloud[4]{};   // weighted layer colour, opacity
		float wind[4]{};    // movement, overcast fraction, resident count
		Sheet sheet[layers]{};
	};

	// Keep the engine's textures in its ownership. Only borrow a matching
	// resident view for this draw. Never demand-load assets on the render thread.
	inline ID3D11ShaderResourceView* Resident(RE::Clouds* a_clouds, unsigned a_index, const char* a_name)
	{
		if (!a_clouds || !a_clouds->clouds[a_index])
			return nullptr;
		const auto* material = netimmerse_cast<RE::BSSkyShaderProperty*>(
			a_clouds->clouds[a_index]->GetGeometryRuntimeData().shaderProperty.get());
		if (!material)
			return nullptr;
		const auto file = [](const char* path) {
			const auto* slash = std::strrchr(path, '\\');
			if (slash) path = slash + 1;
			slash = std::strrchr(path, '/');
			return slash ? slash + 1 : path;
		};
		for (auto* tex : { material->pBaseTexture, material->pBlendTexture }) {
			if (!tex || !tex->rendererTexture || !tex->rendererTexture->resourceView || tex->name.empty() ||
			    _stricmp(file(a_name), file(tex->name.c_str())) != 0)
				continue;
			auto* view = reinterpret_cast<ID3D11ShaderResourceView*>(tex->rendererTexture->resourceView);
			D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
			view->GetDesc(&desc);
			if (desc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D)
				return view;
		}
		return nullptr;
	}

	inline void Read(Parameters& dst, ID3D11ShaderResourceView* (&textures)[layers])
	{
		auto* sky = RE::Sky::GetSingleton();
		auto* current = sky && sky->currentWeather ? StreetWeather::Outdoor(sky->currentWeather) : nullptr;
		if (!current)
			return;
		auto* last = sky->lastWeather ? StreetWeather::Outdoor(sky->lastWeather) : nullptr;
		RE::Sky::COLOR_BLEND weights{};
		RE::TESWeather::ColorTime t1{}, t2{};
		sky->FillColorBlend(weights, current, sky->currentWeatherPct, t1, t2);
		const float seconds = RE::BSShaderManager::State::GetSingleton().timerValues[0];
		unsigned count = 0;
		float sum = 0.f;
		const auto add = [&](RE::TESWeather* weather, float w1, float w2) {
			if (!weather || w1 + w2 < .001f)
				return;
			using F = RE::TESWeather::WeatherDataFlag;
			const float skyCover = weather->data.flags.any(F::kRainy, F::kSnow) ? 1.f :
			                       weather->data.flags.any(F::kCloudy) ? .65f : .1f;
			const float angle = weather->data.windDirection * (6.2831853f / 256.f);
			const float drift = (w1 + w2) * (.001f + weather->data.windSpeed * .000055f) * seconds;
			dst.wind[0] += std::sin(angle) * drift;
			dst.wind[1] += std::cos(angle) * drift;
			dst.wind[2] += (w1 + w2) * skyCover;
			for (unsigned i = 0; i < 32; ++i) {
				const auto& name = weather->cloudTextures[i].textureName;
				if (name.empty() || (weather->cloudLayerDisabledBits & (1u << i)))
					continue;
				const auto* alpha = weather->cloudAlpha[i];
				float a = std::clamp(alpha[t1], 0.f, 1.f) * w1;
				float b = std::clamp(alpha[t2], 0.f, 1.f) * w2;
				if (!(a + b > .001f))
					continue;
				const auto& c = weather->cloudColorData[i][t1];
				const auto& d = weather->cloudColorData[i][t2];
				const float rgb[3] = { (c.red*a + d.red*b) / 255.f, (c.green*a + d.green*b) / 255.f, (c.blue*a + d.blue*b) / 255.f };
				for (unsigned k = 0; k < 3; ++k)
					dst.cloud[k] += rgb[k];
				sum += a + b;
				if (count == layers)
					continue;
				auto* view = Resident(sky->clouds, i, name.c_str());
				if (!view)
					continue;
				auto& sheet = dst.sheet[count];
				textures[count++] = view;
				for (unsigned k = 0; k < 3; ++k)
					sheet.tint[k] = rgb[k] / (a + b);
				sheet.tint[3] = a + b;
				const auto offset = [&](std::int8_t v) {
					return (static_cast<int>(static_cast<std::uint8_t>(v)) - 127) * seconds * .00004f;
				};
				sheet.motion[0] = offset(weather->cloudLayerSpeedX[i]);
				sheet.motion[1] = offset(weather->cloudLayerSpeedY[i]);
			}
		};
		add(current, weights.blend[0], weights.blend[1]);
		add(last, weights.blend[2], weights.blend[3]);
		if (sum > 0.f) {
			for (unsigned k = 0; k < 3; ++k)
				dst.cloud[k] /= sum;
			dst.cloud[3] = std::min(1.f, sum);
		}
		dst.wind[3] = static_cast<float>(count);
		static thread_local unsigned traces = 0;
		if (traces++ < 2)
			logger::info("portal: street sky weather={:08X} opacity={:.2f} overcast={:.2f} resident={}",
				current->GetFormID(), dst.cloud[3], dst.wind[2], count);
	}
}
