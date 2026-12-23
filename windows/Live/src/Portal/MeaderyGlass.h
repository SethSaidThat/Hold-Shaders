// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace Portal::MeaderyGlass
{
    using ID = std::uint32_t;
    inline constexpr ID Room = 0x16BDC;
    inline constexpr ID City = 0x16BB4, Docks = 0x3C;
    inline constexpr ID CityDoor = 0x16C5E, DockDoor = 0x4228C;

    constexpr ID World(ID door, ID linked)
    {
        if (door == CityDoor && linked == 0x42276) return City;
        if (door == DockDoor && linked == 0x4228B) return Docks;
        return 0;
    }

    constexpr bool StockWindow(ID world, ID window)
    {
        if (world == City) return (window >= 0x9F6C9 && window <= 0x9F6CD) || window == 0x9F6CF;
        return world == Docks && (window == 0x9F69E || window == 0x9F69F ||
                                 window == 0x9F6CE || window == 0x9F6D0);
    }

    struct Shell {
        ID ref{}, base{};
        float x{};
    };

    // The two Riften grids each contain a complete, aligned copy of the
    // meadery. Only reuse the opposite bank with its matching shell loaded.
    constexpr Shell Counterpart(ID room, ID window, ID door, ID linked,
                                ID active, ID exit, ID world)
    {
        const auto source = World(door, linked);
        if (room != Room || !StockWindow(source, window) ||
            !world || world == source || World(active, exit) != world) return {};
        if (world == Docks) return {0xF03DE, 0xF03D5, 170752.f};
        if (window == 0x9F69E || window == 0x9F69F) return {0x8C019, 0x8C018, 171776.f};
        return {0xF03D6, 0xF2404, 170752.f};
    }
}
