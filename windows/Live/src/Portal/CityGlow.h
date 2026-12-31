#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// F3708, log only. The game draws Whiterun's far-away window light with one object that covers the
// whole city (WhiterunLODlights). A script on two switches turns it off when the switch's cell is
// attached and on again when it is detached. In report 1409 it was on with the player in the
// streets: an orange copy of a window beside the real one. The log says which step was missing.
#include <cstdint>
#include <format>
#include <string>

namespace Portal::CityGlow
{
	inline constexpr std::uint32_t kGlow = 0x0009C8D4;    // WhiterunLODlights
	inline constexpr std::uint32_t kStreet = 0x000B11EC;  // whiterunLODlightsControlDummy, cell 0001A275 (6,-1)
	inline constexpr std::uint32_t kPalace = 0x000CD66A;  // WhiterunDragonsReachLightsLODDummy
	inline constexpr std::uint32_t kCity = 0x0001A26F;    // WhiterunWorld

	// The sinks below hear every reference of every cell: nothing else is looked at for the others.
	constexpr bool IsSwitch(std::uint32_t a_form) { return a_form == kStreet || a_form == kPalace; }

	struct State
	{
		bool          found = false, on = false, drawn = false;  // the glow itself
		bool          streetScript = false, palaceScript = false;
		std::uint32_t cell = 0, world = 0;  // the player's
	};

	// Seen beside the real windows: the glow is on and the player stands in the city.
	constexpr bool Wrong(const State& a_state) { return a_state.found && a_state.on && a_state.world == kCity; }

	inline std::string Describe(const State& a_state)
	{
		if (!a_state.found) return "the glow isn't in this game";
		return std::format("glow {}, {}; script on the street's switch {}, on the palace's {}; player in {:08X}, world {:08X}",
			a_state.on ? "on" : "off", a_state.drawn ? "drawn" : "not drawn", a_state.streetScript ? "yes" : "no",
			a_state.palaceScript ? "yes" : "no", a_state.cell, a_state.world);
	}

	// Once, when the game's data has loaded.
	void Install();
	// For the log line of once a minute. Empty: nothing wrong.
	std::string StillOn();
}
