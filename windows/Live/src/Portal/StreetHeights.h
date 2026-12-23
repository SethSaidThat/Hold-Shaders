// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "RE/B/BSResourceNiBinaryStream.h"
#include "RE/T/TESWorldSpace.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <vector>

namespace Portal::StreetHeights
{
	namespace detail
	{
		// Read only the SSE terrain layout. An unfamiliar replacement leaves
		// the caller's original height samples in place.
		using Bytes = std::string_view;
		template <class T>
		inline T Read(Bytes b, std::size_t at)
		{
			T value{};
			if (at <= b.size() && sizeof(T) <= b.size() - at)
				std::memcpy(&value, b.data() + at, sizeof(T));
			return value;
		}

		inline Bytes Land(Bytes file)
		{
			if (!file.starts_with("Gamebryo File Format, Version 20.2.0.7\n") ||
				Read<unsigned>(file, 39) != 0x14020007 || Read<unsigned>(file, 52) != 100)
				return {};
			const auto blocks = Read<unsigned>(file, 48);
			if (blocks < 2 || blocks > 64) return {};
			std::size_t p = 56;
			for (int i = 0; i < 3; ++i) p += 1 + Read<unsigned char>(file, p);
			const auto types = Read<unsigned short>(file, p);
			p += 2;
			if (!types || types > 32) return {};
			auto string = [&]() -> Bytes {
				const auto n = Read<unsigned>(file, p);
				p += 4;
				if (p > file.size() || n > file.size() - p) {
					p = file.size() + 1;
					return {};
				}
				p += n;
				return file.substr(p - n, n);
			};
			unsigned shape = types;
			for (unsigned i = 0; i < types; ++i)
				if (string() == "BSTriShape") shape = i;
			if (shape == types) return {};
			const auto table = p;
			p += 6 * blocks;
			const auto strings = Read<unsigned>(file, p);
			p += 8;
			if (strings > 128) return {};
			unsigned land = strings;
			for (unsigned i = 0; i < strings; ++i)
				if (string() == "land") land = i;
			if (land == strings || Read<unsigned>(file, p)) return {};
			p += 4;
			for (unsigned i = 0; i < blocks; ++i) {
				const auto n = Read<unsigned>(file, table + 2 * blocks + 4 * i);
				if (p > file.size() || n > file.size() - p) return {};
				if (Read<unsigned short>(file, table + 2 * i) == shape && Read<unsigned>(file, p) == land)
					return file.substr(p, n);
				p += n;
			}
			return {};
		}

		// One 16-cell tile spans 32 half-cells. Rasterize the actual triangle
		// surface at half-cell centres, ignoring skirts and any WATER shape.
		inline int Sample(Bytes b, int ox, int oy, float (&out)[130][130])
		{
			if (b.size() < 116 || Read<unsigned>(b, 4) || Read<float>(b, 64) != 16.0f) return 0;
			const auto stride = 4u * (Read<unsigned>(b, 100) & 15u);
			const auto tris = Read<unsigned short>(b, 108);
			const auto verts = Read<unsigned short>(b, 110);
			const auto indices = 116u + stride * verts;
			if (stride < 16 || !verts || verts > 8192 || tris > 12288 ||
				indices + 6u * tris > b.size() || Read<unsigned>(b, 112) != stride * verts + 6u * tris)
				return 0;
			struct Point { float x, y, z; };
			bool seen[32][32]{};
			int count = 0, budget = 65536;
			for (unsigned t = 0; t < tris; ++t) {
				Point v[3];
				for (unsigned k = 0; k < 3; ++k) {
					const auto id = Read<unsigned short>(b, indices + 6 * t + 2 * k);
					if (id >= verts) return count;
					auto& q = v[k];
					q = Read<Point>(b, 116 + id * stride);
					if (!(q.x >= -1 && q.x <= 4097 && q.y >= -1 && q.y <= 4097 && std::abs(q.z) <= 8192)) return count;
					q.x = q.x / 128 - 0.5f;
					q.y = q.y / 128 - 0.5f;
				}
				const auto& [a, c, d] = v;
				const float det = (c.x-a.x)*(d.y-a.y) - (d.x-a.x)*(c.y-a.y);
				if (std::abs(det) < 1e-7f) continue;
				const int x0 = std::max({ 0, -ox, int(std::ceil(std::min({a.x,c.x,d.x}))) });
				const int y0 = std::max({ 0, -oy, int(std::ceil(std::min({a.y,c.y,d.y}))) });
				const int x1 = std::min({ 31, 129-ox, int(std::floor(std::max({a.x,c.x,d.x}))) });
				const int y1 = std::min({ 31, 129-oy, int(std::floor(std::max({a.y,c.y,d.y}))) });
				for (int i = x0; i <= x1; ++i) {
					for (int j = y0; j <= y1; ++j) {
						if (--budget < 0) return count;
						if (seen[i][j]) continue;
						const float u = ((i-a.x)*(d.y-a.y) - (j-a.y)*(d.x-a.x))/det;
						const float w = ((j-a.y)*(c.x-a.x) - (i-a.x)*(c.y-a.y))/det;
						if (u < -1e-5f || w < -1e-5f || u+w > 1.00001f) continue;
						out[i+ox][j+oy] = 16 * (a.z + u*(c.z-a.z) + w*(d.z-a.z));
						seen[i][j] = true;
						++count;
					}
				}
			}
			return count;
		}
	}

	// One small batch while the door is still closed. If a door was
	// already open when the player arrived, use the height record until
	// the full set is available, so individual tiles never pop into view.
	struct Reader
	{
		int next = 0;
		int filled = 0;
		float longest = 0;
		bool done = false;

		void Step(RE::TESWorldSpace* world, int x, int y, float (&heights)[130][130])
		{
			if (done) return;
			const auto* name = world->GetFormEditorID();
			if (!name || !*name || std::strlen(name) > 96 || std::strpbrk(name, "\\/:.")) {
				done = true;
				return;
			}
			std::vector<char> bytes;
			const auto begin = std::chrono::steady_clock::now();
			const int left = (x-65) & ~31, bottom = (y-65) & ~31;
			const int columns = 1 + (x+64-left) / 32;
			const int rows = 1 + (y+64-bottom) / 32;
			int reads = 0;
			while (next < columns * rows && reads < 2) {
				const int tx = left + (next / rows) * 32;
				const int ty = bottom + (next % rows) * 32;
				++next;
				const int ox = tx-x+65, oy = ty-y+65;
				// Half-cell samples outside every possible view ray.
				const float dx = std::max(0.f, std::abs(ox - 49.f) - 15.5f);
				const float dy = std::max(0.f, std::abs(oy - 49.f) - 15.5f);
				if (dx*dx + dy*dy > 66*66) continue;
				++reads;
				char path[256];
				std::snprintf(path, sizeof(path), "meshes\\terrain\\%s\\%s.16.%d.%d.btr", name, name, tx/2, ty/2);
				RE::BSResourceNiBinaryStream file(path);
				if (!file.good() || !file.stream) continue;
				const auto n = file.stream->totalSize;
				if (n < 256 || n > 256 * 1024) continue;
				bytes.resize(n);
				if (file.read(bytes.data(), n))
					filled += detail::Sample(detail::Land({ bytes.data(), n }), ox, oy, heights);
			}
			done = next == columns * rows;
			longest = std::max(longest, std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-begin).count());
		}
	};
}
