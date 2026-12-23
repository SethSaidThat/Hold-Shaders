#pragma once

#include <cstdint>

namespace Portal::WhiterunGlass
{
	using ID = std::uint32_t;
	constexpr bool Gallery(ID cell)
	{
		return cell == 0x165A3 || cell == 0x80C6A || cell == 0x165A7;
	}
	constexpr bool Interior(ID cell, ID base)
	{
		if (cell == 0x165B7) return base == 0x5D1D0;
		if (cell == 0x1DB4E && base == 0x6181B) return true;
		if (cell == 0x36ED6) return base == 0x6B978;
		if (cell == 0x165B2) return base == 0x3EE48 || base == 0x3EE4D;
		if (cell == 0x165B3) return base == 0x5D1D1;
		if (cell == 0x15207 || cell == 0x1605E || cell == 0x165AF) return base == 0x5D1D1;
		if (cell == 0x165A3) return base == 0x87801 || base == 0xD06CD || base == 0x878C1;
		if (cell == 0x80C6A) return base == 0x87801;
		return cell == 0x165A7 && (base == 0x73B89 || base == 0x73B8A || base == 0x73BFF ||
		       base == 0x73C40 || base == 0x73C1A || base == 0x73C17);
	}
	constexpr bool CastleShell(ID cell, ID ref, ID base)
	{
		if (cell == 0x165A3) return (ref == 0x56ABF && base == 0x56ABC) || (ref == 0x56AC0 && base == 0x56ABB);
		return cell == 0x80C6A && ((ref == 0x8FC42 && base == 0x8FC41) || (ref == 0x56AC2 && base == 0x56ABD));
	}
	// Some towers have more exterior openings than the rooms within.
	constexpr bool Separate(float across, float rise, float combinedWidth, float combinedHeight)
	{
		return across >= combinedWidth * .5f || rise >= combinedHeight * .5f;
	}
}
