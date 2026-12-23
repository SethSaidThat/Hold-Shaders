// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include "Portal/WhiterunGlass.h"

namespace {
    using ID = std::uint32_t;
    namespace WindowForms {
        constexpr ID runtime(ID id) { return id; }
        struct Index { bool owns(unsigned slot, ID id) const { return slot == (id >> 24); } };
        Index files() { return {}; }
    }
    #include "Portal/GlassArch.inl"

    using Portal::WhiterunGlass::Interior;
    float marker(const GlassArch& a) {
        float v[8]{};
        a.constants(v);
        return v[7];
    }
    bool rounded(const GlassArch& a, float expected) {
        const float peak = .5f*a.fullHeight + a.lift;
        const float edge = peak+a.slope+a.turn1*(1.f-a.first)+a.turn2*(1.f-a.second);
        return a.lift>0.f && std::abs(peak-expected)<.01f && edge>0.f && edge<peak && marker(a)==0.f;
    }
}

int main() {
    for (ID ref : {0x5D1BC,0x5D1C3,0x617D2,0x617DB}) {
        const bool shop=ref==0x617D2 || ref==0x617DB;
        ID room=shop ? 0x6181B : 0x5D1D0, street=shop ? 0x22E46 : 0x1CD25;
        if (!Interior(shop ? 0x1DB4E : 0x165B7,room)) return 1;
        for (float w : {24.4686f,24.6279f})
            if (marker(archFor(room,room,ref,w,104.943f,false,true,false))!=-2.f) return 2;
        if (marker(archFor(street,room,ref,22.0696f,88.9427f,true,true,false))!=-2.f ||
            marker(archFor(0xBAD,room,ref,22.0696f,88.9427f,true,true,false))!=0.f) return 3;
    }
    for (ID ref : {0x5D63F,0x7CDA7,0x7D68F,0x56FAD,0x56FB2,0x56FB9,0x56FBB}) {
        const ID street=ref==0x5D63F ? 0x2CC5F : ref==0x7CDA7 || ref==0x7D68F ? 0x7CD56 : 0x3CDEE;
        if (marker(archFor(0x5D1D1,0x5D1D1,ref,136,53,false,true,false))!=-4.f ||
            marker(archFor(street,0x5D1D1,ref,96.98f,50.12f,true,true,false))!=-4.f ||
            marker(archFor(street,0x5D1D1,ref,96.98f,50.12f,true,true,true))!=0.f ||
            marker(archFor(street,0x5D1D1,ref,104.f,50.12f,true,true,false))!=0.f) return 4;
    }
    for (ID ref : {0x6B979,0x56E24,0x56E30,0x56E25,0x56E2C}) {
        const bool guard=ref==0x6B979;
        const ID room=guard ? 0x6B978 : ref==0x56E24 || ref==0x56E30 ? 0x3EE48 : 0x3EE4D;
        if (!Interior(guard ? 0x36ED6 : 0x165B2,room)) return 5;
        if (!rounded(archFor(room,room,ref,58.4565f,127.3597f,false,true,false),63.58f)) return 6;
        if (!rounded(archFor(guard ? 0x6B092 : 0x3DE2E,room,ref,guard ? 41.275f : 43.073f,
                guard ? 91.24f : 92.639f,true,true,false),guard ? 45.58f : 46.22f)) return 7;
    }
    if (marker(archFor(0x5D1D1,0x5D1D1,0x88888,136,53,false,true,false))!=0.f) return 8;
    if (Interior(0x165B7,0x6B978) || Interior(0x165A7,0x5D1D1)) return 9;
    return 0;
}
