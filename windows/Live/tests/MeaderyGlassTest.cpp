// SPDX-License-Identifier: GPL-3.0-or-later
#include "Portal/MeaderyGlass.h"
#include <cassert>
#include <array>

int main()
{
    using namespace Portal::MeaderyGlass;
    constexpr std::array<ID,10> windows{
        0x9F6C9,0x9F6CA,0x9F6CB,0x9F6CC,0x9F6CD,0x9F6CF,
        0x9F69E,0x9F69F,0x9F6CE,0x9F6D0
    };
    for (unsigned i=0; i<windows.size(); ++i) {
        const auto ref=windows[i];
        const bool city=i<6;
        const auto source=city ? CityDoor : DockDoor;
        const auto link=city ? 0x42276u : 0x4228Bu;
        const auto active=city ? DockDoor : CityDoor;
        const auto exit=city ? 0x4228Bu : 0x42276u;
        const auto world=city ? Docks : City;
        const auto match=Counterpart(Room,ref,source,link,active,exit,world);
        assert(match.ref==(city ? 0xF03DEu : (i<8 ? 0x8C019u : 0xF03D6u)));
        assert(match.base==(city ? 0xF03D5u : (i<8 ? 0x8C018u : 0xF2404u)));
        assert(!Counterpart(Room+1,ref,source,link,active,exit,world).ref);
        assert(!Counterpart(Room,ref+0x1000000u,source,link,active,exit,world).ref);
        assert(!Counterpart(Room,ref,source,link+1,active,exit,world).ref);
        assert(!Counterpart(Room,ref,source,link,active,exit+1,world).ref);
        assert(!Counterpart(Room,ref,source,link,active,exit,0).ref);
        assert(!Counterpart(Room,ref,source,link,source,link,World(source,link)).ref);
        assert(!Counterpart(Room,ref,active,exit,source,link,World(source,link)).ref);
    }
}
