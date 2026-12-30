// F2599. Desk test of WindowShadows.h, no game. usage: WindowShadowsTest <Windows.tsv> [cell]
// The split of the shadow distance is the game's own (ID 108496, 1.7.104).
#define near  // as <Windows.h> has them: the plugin includes it first
#define far
#include "Portal/WindowShadows.h"
#include <cstdio>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
using namespace Portal::WindowShadows;
static int failed = 0;
static void Check(bool ok, const char* what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++failed; }
struct Window { Vec in{}, out{}; float c = 1, s = 0, scale = 1; };
static View Camera(const Window& w, const Vec& eye, float yaw, float pitch)
{
	const float d[3]{ eye[0] - w.in[0], eye[1] - w.in[1], eye[2] - w.in[2] };
	View v;
	v.at = { w.out[0] + w.scale * (w.c * d[0] - w.s * d[1]), w.out[1] + w.scale * (w.s * d[0] + w.c * d[1]), w.out[2] + w.scale * d[2] };
	const float t = yaw + std::atan2(w.s, w.c), cy = std::cos(t), sy = std::sin(t), cp = std::cos(pitch), sp = std::sin(pitch);
	v.forward = { cy * cp, sy * cp, sp }; v.up = { -cy * sp, -sy * sp, cp }; v.right = { sy, -cy, 0 };
	const float g = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) * w.scale;
	v.nearZ = std::max(15.f, g * 0.6f);
	return v;
}
// start and end of the two maps, as the game sets them
static void Game(float n, float f, float share, float* s, float* e)
{
	s[0] = n; e[0] = FirstEnd(n, f, share) + 100.f; s[1] = e[0] - 200.f; e[1] = f + 100.f;
}
int main(int argc, char** argv)
{
	const Sides sides{ -1.19f, 1.19f, -0.5f, 0.5f };  // 3440x1440
	std::mt19937 rng(7);
	std::uniform_real_distribution<float> r(-1, 1), p(0, 1);
	std::map<std::string, std::vector<Window>> cells;
	std::ifstream file(argc > 1 ? argv[1] : "Windows.tsv");
	std::string line; std::getline(file, line);
	while (std::getline(file, line)) {
		std::vector<std::string> q; std::stringstream ss(line); std::string x;
		while (std::getline(ss, x, '\t')) q.push_back(x);
		if (q.size() < 18) continue;
		const auto f = [&](int i) { return std::strtof(q[i].c_str(), nullptr); };
		Window w; w.in = { f(5), f(6), f(7) }; w.out = { f(12), f(13), f(14) };
		w.c = f(8) * f(15) + f(9) * f(16); w.s = f(8) * f(16) - f(9) * f(15);
		const float l = std::hypot(w.c, w.s); if (l < .5f) continue; w.c /= l; w.s /= l; w.scale = f(17) > .1f ? f(17) : 1.f;
		cells[q[0]].push_back(w);
	}
	Check(cells.size() > 100, "the real window table is read");
	{
		if (cells["00016A0E"].empty()) return 1;
		const Window w = cells["00016A0E"].front();
		const View v = Camera(w, { w.in[0] + 200, w.in[1] + 100, w.in[2] }, .3f, -.1f);
		const auto fit = Fit({ v }, sides);
		Check(fit && fit->at == v.at && fit->nearZ == v.nearZ && fit->furthest == 0, "one window keeps its own camera");
	}
	const std::string inn1 = argc > 2 ? argv[2] : "00016A0E";  // the Winking Skeever
	long picks = 0, outside = 0, wrongMap = 0, shorter = 0, reachOff = 0, frames = 0, before = 0, after = 0, inn = 0, innBefore = 0, innAfter = 0;
	float worst = 0;
	double coarser = 0; long shared = 0; float most = 0;
	for (const auto& [cell, all] : cells) for (int k = 0; k < 40; ++k) {
		const float reach = k % 2 ? 3000.f : 10000.f, share = std::min(.5f, 2000.f / 10000.f), limit = std::min(1024.f, reach * .25f);
		const auto& a = all[rng() % all.size()];
		const Vec eye{ a.in[0] + 500 * r(rng), a.in[1] + 500 * r(rng), a.in[2] + 60 * r(rng) };
		const float yaw = 3.14159f * r(rng), pitch = .4f * r(rng);
		// the six nearest walls
		auto walls = all;
		std::ranges::sort(walls, {}, [&](const Window& w) { return std::hypot(w.in[0] - eye[0], w.in[1] - eye[1], w.in[2] - eye[2]); });
		if (walls.size() > 6) walls.resize(6);
		std::vector<View> views;
		for (const auto& w : walls) views.push_back(Camera(w, eye, yaw, pitch));
		const auto groups = Groups(views, sides, limit, reach, share);
		const int count = 1 + *std::ranges::max_element(groups);
		++frames; before += long(views.size()); after += count;
		if (cell == inn1) { ++inn; innBefore += long(views.size()); innAfter += count; }
		for (int g = 0; g < count; ++g) {
			std::vector<View> members;
			for (std::size_t i = 0; i < views.size(); ++i) if (groups[i] == g) members.push_back(views[i]);
			const auto fit = Fit(members, sides);
			if (!fit) { ++outside; continue; }
			most = std::max(most, fit->furthest);
			float s[2], e[2];
			Game(fit->nearZ, reach + fit->furthest, members.size() > 1 ? FirstShare(*fit, reach, share) : share, s, e);
			for (std::size_t i = 0; i < members.size(); ++i) {
				const auto& v = members[i];
				float ws[2]{ s[0], s[1] }, we[2]{ e[0], e[1] }, os[2], oe[2];
				ForWindow(ws, we, 2, fit->behind[i], fit->furthest);
				Game(v.nearZ, reach, share, os, oe);
				if (members.size() > 1) { ++shared; coarser += (e[0]) / oe[0]; }
				if (we[0] < oe[0] - 1.f) ++shorter;
				if (std::abs(we[1] - oe[1]) > .5f) ++reachOff;
				if (v.nearZ >= reach) continue;  // further away than the shadows reach
				for (int t = 0; t < 40; ++t) {
					const float d = v.nearZ + p(rng) * (reach - v.nearZ), x = d * sides.right * r(rng), y = d * sides.top * r(rng);
					Vec q; for (int j = 0; j < 3; ++j) q[j] = v.at[j] + d * v.forward[j] + x * v.right[j] + y * v.up[j] - fit->at[j];
					const float D = Dot(q, v.forward), X = Dot(q, v.right), Y = Dot(q, v.up), tol = .02f + D * 2e-4f;
					++picks;
					worst = std::max({ worst, (fit->nearZ - D), D * sides.left - X, X - D * sides.right, D * sides.bottom - Y, Y - D * sides.top });
					if (D < fit->nearZ - tol || X < D * sides.left - tol || X > D * sides.right + tol || Y < D * sides.bottom - tol || Y > D * sides.top + tol) ++outside;
					// the shader: below start 1 the first map, beyond end 0 the second, both in between
					const bool one = d < we[0], two = d > ws[1];
					if ((one && D > e[0] + tol) || (two && D < s[1] - tol) || (two && D > e[1] + tol)) ++wrongMap;
				}
			}
		}
	}
	std::printf("      %ld frames, %ld points: outside the shared camera %ld, in a map that doesn't hold them %ld\n", frames, picks, outside, wrongMap);
	std::printf("      furthest outside: %.3f units\n", worst);
	std::printf("      pairs of maps a frame: before %.2f, now %.2f; %s before %.2f, now %.2f\n", double(before) / frames, double(after) / frames, inn1.c_str(), double(innBefore) / inn, double(innAfter) / inn);
	std::printf("      shared camera at most %.0f behind; the first map covers %.2f times the depth\n", most, coarser / std::max(1L, shared));
	Check(outside == 0, "the shared camera sees all that each window sees");
	Check(wrongMap == 0, "each point is read from a map that holds it");
	Check(shorter == 0, "the sharp map reaches as far as each window's own");
	Check(reachOff == 0, "the shadows end where they ended");
	Check(after * 10 < before * 6 && innAfter * 10 < innBefore * 6, "far fewer maps are drawn");
	return failed != 0;
}
