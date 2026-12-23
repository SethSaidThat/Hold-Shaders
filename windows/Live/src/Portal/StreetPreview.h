// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace Portal::StreetPreview
{
	using ID = std::uint32_t;

	// A locked street entrance can leave an unused interior door as the
	// only candidate, or leave a room with no usable portal at all.
	constexpr ID Entrance(ID room)
	{
		switch (room) {
		case 0x161FF: return 0xBCCB3;  // Goldenglow Estate
		case 0x138CD: return 0x173C4;  // Morthal Guardhouse
		case 0x138E1: return 0x1735A;  // Alva's House
		case 0x1522F: return 0x15A2D;  // Pinewatch
		case 0x165B5: return 0x165D9;  // Jorrvaskr
		case 0x19454: return 0x199D9;  // Emperor's Tower
		case 0xCAB92: return 0x109685; // Arch-Mage's Quarters
		case 0x16784: return 0x1680E;  // Aretino Residence
		case 0x240B7: return 0x240CA;  // Silus's house
		case 0x6DAA0: return 0x75A4B;  // Thalmor Embassy barracks
		case 0x7C98B: return 0x7C98F;  // Thalmor Embassy reception
		default: return 0;
		}
	}

	// Frostmoth's exterior return is keyed. A view out of the fort
	// uses the Dragonborn slot resolved from the current load order.
	constexpr bool HasPreview(ID room, ID fort)
	{
		return Entrance(room) || (fort && room == fort);
	}

	constexpr bool FortView(ID room, ID door, ID linked, ID world, ID fort)
	{
		if (!fort || room != fort || (fort & 0xFFFFFF) != 0x142F8) return false;
		const ID file = fort & 0xFF000000;
		// The loft and the ground floor use different exits onto Solstheim.
		if (!file || world != (file | 0x800)) return false;
		return (door == (file | 0x1F3AB) && linked == (file | 0x17CFA)) ||
		       (door == (file | 0x1F34A) && linked == (file | 0x17C72));
	}

	constexpr bool Matches(ID room, ID door, ID linked, ID world)
	{
		// Multiple exits to the same street. Keep the interior-to-exterior
		// direction strict and exclude the hall's downstairs door.
		if (room == 0x165B5) {
			return world == 0x1A26F &&
			       ((door == 0x165D9 && linked == 0x41248) || (door == 0x75D7F && linked == 0x1A702) ||
			        (door == 0x75D6B && linked == 0x4816B) || (door == 0x75D6C && linked == 0x4816A));
		}
		if (room == 0xCAB92) {
			return world == 0x3C &&
			       ((door == 0x109685 && linked == 0x107F03) || (door == 0x109686 && linked == 0x107F02));
		}
		// The party hall overlooks Tamriel through three keyed returns.
		// Select only an original pair for the glass, never the basement.
		if (room == 0x7C98B) {
			return world == 0x3C &&
			       ((door == 0x7C98F && linked == 0x361EE) ||
			        (door == 0x7C98E && linked == 0x36320) ||
			        (door == 0x7CB74 && linked == 0x36516));
		}
		if (!door || door != Entrance(room)) return false;
		if (room == 0x19454) return world == 0x37EDF && linked == 0x37F3D;
		if (room == 0x1522F) return world == 0x3C && linked == 0x15E65;
		if (room == 0x6DAA0) return world == 0x3C && linked == 0x74069;
		// The Aretino house opens into the walled city of Windhelm.
		if (room == 0x16784) return world == 0x1691D && linked == 0x16966;
		return world == 0x3C &&
		       ((door == 0xBCCB3 && linked == 0xBCCB4) ||
		        (door == 0x173C4 && linked == 0x177B2) ||
		        (door == 0x1735A && linked == 0x177B8) ||
		        (door == 0x240CA && linked == 0x240BA));
	}

	// Native travel during the opening fight is independent of the
	// measured glass. Keep both directions behind manual exclusions.
	constexpr bool HallView(ID room, ID door, ID linked, ID world, bool off, bool otherOff)
	{
		return room == 0x165B5 && !off && !otherOff && Matches(room, door, linked, world);
	}

	constexpr bool HallFromStreet(ID room, ID outside, ID inside, ID world, bool off, bool otherOff)
	{
		return HallView(room, inside, outside, world, off, otherOff);
	}

	constexpr bool Jail(ID door, ID linked, ID target)
	{
		return door == 0xEC551 && linked == 0x5E68C && target == 0x5D010;
	}

	// The Morthal windows look onto the street, even with the jail in use.
	constexpr bool SeparateStreet(ID room, ID door, ID linked, ID world, bool merge, int slots)
	{
		return room == 0x138CD && Matches(room, door, linked, world) && !merge && slots > 1;
	}

	// Only demote a closed preview. A redirected door, another quest
	// destination or a door in use keeps the normal travel policy.
	constexpr bool Idle(ID room, ID door, ID linked, ID target, float distance, bool wanted, bool shown)
	{
		if (wanted || !(distance > (shown ? 280.f : 192.f))) return false;
		switch (room) {
		case 0x161FF:
			return (door == 0x2D4A9 && linked == 0x2D4AA && target == 0x2D3E8) ||
			       (door == 0x2D4A7 && linked == 0x2D4AB && target == 0x2D3E7);
		case 0x138CD: return Jail(door, linked, target);
		case 0x138E1: return door == 0x10CEEB && linked == 0x10CF16 && target == 0x10CEEA;
		default: return false;
		}
	}
}
