// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// F3726, logging only: why the window in the middle of the screen shows its view or its plain glass (report 1409: "only from up
// close"). The numbers are those of LiveViews' inFront and PortalManager's kWarmDistance. No game type in here.
namespace Portal::LookedAt
{
	struct Window
	{
		float distance;   // from the camera
		float side;       // above 0: the camera is on the side that shows the view, as in inFront
		bool  ready;      // the space behind it is loaded
		bool  drawn;      // its view is drawn in this frame
		bool  overLimit;  // left out: more windows in view than are drawn at once
	};
	constexpr float kViewDistance = 2600.f;
	inline const char* Why(const Window& a_window)
	{
		if (a_window.drawn) {
			return "its view is drawn";
		}
		if (a_window.side <= 0.f) {
			return "plain glass: seen from behind";
		}
		if (a_window.overLimit) {
			return "plain glass: more windows in view than are drawn at once";
		}
		if (a_window.distance > kViewDistance) {
			return "plain glass: too far away for a view";
		}
		if (!a_window.ready) {
			return "plain glass: the space behind it isn't loaded";
		}
		return "plain glass: the window or its wall was moved or changed, or is outside the screen";
	}
}
