#pragma once

// F2599: one pair of sun shadow maps for all the windows that look into the street the same way.
//
// Every window wall has its own place outside, so every window drew the street's two shadow maps again, up to six
// times a frame. The cameras of windows with the same turn differ only in where they stand, and little: one camera
// some way behind them sees everything they see. The maps are drawn once for that camera, and each window reads them
// with its own distances (the shaders pick the map by the distance from the window's own camera).
// No game types in here: windows/Tests/WindowShadowsTest.cpp runs it at the desk.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <vector>

namespace Portal::WindowShadows
{
	using Vec = std::array<float, 3>;

	inline float Dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

	struct View
	{
		Vec   at{};
		Vec   forward{}, up{}, right{};  // unit length
		float nearZ = 1.f;
	};

	// The frustum's sides, as slopes (NiFrustum of a perspective camera)
	struct Sides
	{
		float left = -1.f, right = 1.f, bottom = -1.f, top = 1.f;
	};

	struct Shared
	{
		Vec                at{};
		float              nearZ = 1.f;
		float              furthest = 0.f;  // the largest of behind
		float              latestNear = 1.f;  // the largest near of the windows
		std::vector<float> behind;          // per window: how far the shared camera stands behind it, along the view
	};

	inline bool SameTurn(const View& a, const View& b)
	{
		constexpr float same = 2e-4f;  // 2 units, 10000 away
		const auto      alike = [](const Vec& x, const Vec& y) {
			return std::abs(x[0] - y[0]) < same && std::abs(x[1] - y[1]) < same && std::abs(x[2] - y[2]) < same;
		};
		return alike(a.forward, b.forward) && alike(a.up, b.up);
	}

	// The nearest camera with the windows' turn whose picture holds all of theirs. One window: its own camera.
	inline std::optional<Shared> Fit(const std::vector<View>& a_views, const Sides& a_sides)
	{
		if (a_views.empty() || !(a_sides.right > a_sides.left) || !(a_sides.top > a_sides.bottom)) return std::nullopt;
		const auto& first = a_views.front();
		if (a_views.size() == 1) return Shared{ first.at, first.nearZ, 0.f, first.nearZ, { 0.f } };
		constexpr float big = std::numeric_limits<float>::max();
		// Along one axis across the view: a camera at `a`, `back` behind the first one, holds the window at (f, r) when
		// (f + back) * low <= r - a <= (f + back) * high.
		struct Axis
		{
			float low, high, most = -big, least = big;
			void  Add(float f, float r)
			{
				most = std::max(most, r - f * high);
				least = std::min(least, r - f * low);
			}
			float Back() const { return (most - least) / (high - low); }
			float At(float back) const { return 0.5f * ((most - back * high) + (least - back * low)); }
		};
		Axis               across{ a_sides.left, a_sides.right }, upward{ a_sides.bottom, a_sides.top };
		std::vector<float> ahead;
		for (const auto& view : a_views) {
			if (!SameTurn(first, view)) return std::nullopt;
			const Vec   offset{ view.at[0] - first.at[0], view.at[1] - first.at[1], view.at[2] - first.at[2] };
			const float f = Dot(offset, first.forward);
			ahead.push_back(f);
			across.Add(f, Dot(offset, first.right));
			upward.Add(f, Dot(offset, first.up));
		}
		const float back = std::max(across.Back(), upward.Back());
		const float a = across.At(back), u = upward.At(back);
		Shared      out;
		out.nearZ = big;
		for (std::size_t i = 0; i < 3; ++i) {
			out.at[i] = first.at[i] - back * first.forward[i] + a * first.right[i] + u * first.up[i];
		}
		for (std::size_t i = 0; i < a_views.size(); ++i) {
			const float behind = std::max(0.f, ahead[i] + back);
			out.behind.push_back(behind);
			out.furthest = std::max(out.furthest, behind);
			out.nearZ = std::min(out.nearZ, a_views[i].nearZ + behind);
			out.latestNear = i ? std::max(out.latestNear, a_views[i].nearZ) : a_views[i].nearZ;
		}
		return out;
	}

	// Where the game ends the first (sharp) shadow map, without its overlap (ID 108496): between an even and a
	// geometric split, at a_share = min(fShadowDistance / 2, fFirstSliceDistance) / fShadowDistance.
	inline float FirstEnd(float a_near, float a_far, float a_share)
	{
		a_near = std::max(a_near, 1.f);
		return 0.5f * (a_near * std::pow(a_far / a_near, a_share) + a_near + (a_far - a_near) * a_share);
	}

	// The share with which the shared camera's first map reaches as far for every window as the window's own did.
	// At most half, as the game has it.
	inline float FirstTarget(const Shared& a_fit, float a_far, float a_share)
	{
		return FirstEnd(a_fit.latestNear, a_far, a_share) + a_fit.furthest;
	}
	inline float FirstShare(const Shared& a_fit, float a_far, float a_share)
	{
		const float target = FirstTarget(a_fit, a_far, a_share);
		float       low = a_share, high = std::max(a_share, 0.5f);
		for (int i = 0; i < 24; ++i) {
			const float middle = 0.5f * (low + high);
			(FirstEnd(a_fit.nearZ, a_far + a_fit.furthest, middle) < target ? low : high) = middle;
		}
		return high;
	}

	// Which windows share: the same turn, a shared camera no more than a_most behind any of them (further back, the
	// maps would get too coarse for the street in front), and a sharp map that still reaches as far for each. One
	// number per window; the same number shares.
	inline std::vector<int> Groups(const std::vector<View>& a_views, const Sides& a_sides, float a_most, float a_far, float a_share)
	{
		std::vector<int>               group(a_views.size(), -1);
		std::vector<std::vector<View>> members;
		for (std::size_t i = 0; i < a_views.size(); ++i) {
			for (std::size_t g = 0; g < members.size() && group[i] < 0; ++g) {
				auto trial = members[g];
				trial.push_back(a_views[i]);
				const auto fit = Fit(trial, a_sides);
				if (fit && fit->furthest <= a_most &&
					FirstEnd(fit->nearZ, a_far + fit->furthest, std::max(a_share, 0.5f)) >= FirstTarget(*fit, a_far, a_share)) {
					members[g] = std::move(trial);
					group[i] = static_cast<int>(g);
				}
			}
			if (group[i] < 0) {
				group[i] = static_cast<int>(members.size());
				members.push_back({ a_views[i] });
			}
		}
		return group;
	}

	// The game's split distances for the shared camera, as one window sees them. The last one ends where the window's
	// own maps would have ended (the shared camera's shadow distance is longer by a_furthest), so the shadows fade out
	// as they did.
	inline void ForWindow(float* a_start, float* a_end, std::size_t a_count, float a_behind, float a_furthest)
	{
		if (!a_count) return;
		const float reach = a_end[a_count - 1] - a_furthest;
		for (std::size_t i = 0; i < a_count; ++i) {
			a_start[i] -= a_behind;
			a_end[i] = i + 1 == a_count ? reach : a_end[i] - a_behind;
		}
	}
}
