// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace
{
    using ID = std::uint32_t;

    // Exercise a shifted Dawnguard slot without loading the game.
    namespace WindowForms {
        constexpr ID runtime(ID id) {
            return (id>>24)==2 ? (id&0xFFFFFFu)|0x07000000u : id;
        }
        struct Index {
            bool owns(unsigned slot,ID id) const { return slot==(id>>24); }
        };
        Index files() { return {}; }
    }

    #include "Portal/GlassArch.inl"

    bool close(float a,float b) { return std::abs(a-b)<.001f; }

    bool pairedTips(const GlassArch& arch,float scale) {
        float c[8]{};
        arch.constants(c);
        if (!arch.mirrorFoot || arch.lancet || c[7]!=-3.f || c[0]!=0.f ||
            !close(arch.span,21.6f*scale) || !close(arch.fullHeight,92.2f*scale)) return false;
        // Evaluate the slope changes as packed for the glass shader.
        const auto inside=[&](float x,float z) {
            const float radial=std::abs(x)*scale*2.f/arch.span;
            float half=arch.fullHeight*.5f;
            for(int i=0;i<3;++i) half+=c[1+i]*std::max(0.f,radial-c[4+i]);
            return radial<=1.f && std::abs(z)*scale<=half;
        };
        for (float side : {-1.f,1.f}) {
            for (float end : {-1.f,1.f}) {
                // Just inside each measured glass-to-stone joint and just beyond it.
                if (!inside(0.f,end*46.f) || inside(0.f,end*46.22f) ||
                    !inside(side*4.552f,end*42.1f) || inside(side*4.552f,end*42.3f) ||
                    !inside(side*7.818f,end*37.5f) || inside(side*7.818f,end*37.72f) ||
                    !inside(side*10.79f,end*30.4f) || inside(side*10.79f,end*30.6f) ||
                    inside(side*10.88f,0.f)) return false;
            }
        }
        return true;
    }
}

int main()
{
    constexpr ID room=WindowForms::runtime(0x02009B7F);
    if (!pairedTips(archFor(room,room,0x07009B80,15.f,59.f,false,false,false),1.f)) return 1;
    for (ID ref : {0x07019808u,0x07019809u})
        if (!pairedTips(archFor(room,room,ref,12.9f,50.74f,false,false,false),.86f)) return 2;
    for (ID shell : {0x0700098Fu,0x0700DD58u,0x0700DD59u,0x0700DD5Cu})
        if (!pairedTips(archFor(shell,room,0x07009B80,15.f,59.f,true,false,false),1.f)) return 3;

    constexpr ID tower=0x0700098F;
    if (archFor(tower,room,1,15.f,59.f,true,false,true).mirrorFoot ||
        archFor(tower,room,1,15.f,59.f,true,true,false).mirrorFoot ||
        archFor(tower,room,1,12.9f,50.74f,true,false,false).mirrorFoot ||
        archFor(tower,0x02009B7F,1,15.f,59.f,true,false,false).mirrorFoot ||
        archFor(room,room,1,15.f,59.f,true,false,false).mirrorFoot ||
        archFor(room,room,1,15.f,64.f,false,false,false).mirrorFoot) return 4;

    float c[8]{};
    archFor(0x3EE55,0x3EE55,1,18.85f,61.25f,false,true,false).constants(c);
    return c[7]==-2.f ? 0 : 5;
}
