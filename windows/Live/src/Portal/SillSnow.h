// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>

// Window-local units. X runs along the outside ledge, Y is up and Z
// points into the street. Heights and offsets refer to the shared pane.
namespace SillSnow {
struct Opening {
    float width,height,glassHeight,u0,u1,seed,drift;
    bool sash,diamond;
    bool gallery{};
    bool fullShack{};
};

// WRHouseShack01's six lights reach the timber. Older inset tables and
// replacement shells still need the ordinary diamond-pane allowance.
inline bool fullShackPane(unsigned cell,unsigned base,float width,float height) {
    return base==0x00021EB2u && (cell==0x000165ACu || cell==0x000165ADu || cell==0x000165AEu)
        && width>60.53f && width<60.56f && height>35.68f && height<35.71f;
}
struct Vertex {
    float x,y,z,along,curve;
};
struct Rib {float depth,rise;};
// Wind packs snow against the glazing. The loose edge feathers out along
// the ledge. The last three points bury the skirt and close the back.
inline constexpr Rib profile[]={
    {0,1.f},{.12f,.97f},{.24f,.88f},{.39f,.73f},{.56f,.51f},
    {.69f,.32f},{.81f,.18f},{.91f,.09f},{1.f,.026f},{1.f,-.07f},
    {0,-.07f},{0,1.f}
};
inline constexpr unsigned sections=36;
inline constexpr unsigned ribs=sizeof(profile)/sizeof(*profile);
inline constexpr unsigned capacity=2*sections*(2*ribs+2);

inline float crest(float u,float seed) {
    const float edge=2.f*u-1.f;
    return .81f+.18f*edge*edge+.26f*std::sin(14.f*u+seed)
        +.17f*std::sin(31.f*u-2.3f*seed)+.069f*std::sin(68.f*u+seed*3.f)
        +.027f*std::sin(131.f*u+seed);
}

// One triangle strip for both ledges. Duplicate only the joining vertices
// so no triangle can stretch across the empty glass between the two.
template<class Emit>
unsigned build(const Opening& p,Emit emit) {
    if(!(p.drift>.018f && p.width>2 && p.height>2 && p.glassHeight>2)) return 0;
    const float amount=std::min((p.drift-.018f)/.982f,1.f);
    const float scale=p.height/p.glassHeight;
    const float height=(.054f+.085f*amount)*std::min(82.f,p.glassHeight)*scale*amount;
    // The measured street table insets the glazing inside the timber.
    // The monastery's 64 and 128 unit lights both leave three units
    // of stone below the live rectangle (Tools/HighHrothgar.py).
    const float insetY=p.fullShack ? 0.f : p.gallery ? 3.f : p.diamond ? (p.u1-p.u0<.5f ? .9f : (p.height<60 ? 1.2f : .55f)) :
                       (p.sash ? 0.f : 1.65f);
    const float inset=p.sash ? .068f : 0.f;
    const bool rail=p.sash || (p.diamond && p.glassHeight>140.f);
    unsigned count=0;
    Vertex last{};
    const auto push=[&](const Vertex& v) {emit(v); last=v; ++count;};
    std::array<Vertex,ribs> prior{},next{};
    for(int ledge=0;ledge<=(rail ? 1 : 0);++ledge) {
        const float sill=(p.sash ? (ledge ? .53f : .076f) : (ledge ? .45f+1.4f/p.glassHeight : 0.f))*p.height;
        const float floor=sill-(ledge ? .18f : insetY)-.09f;
        // Whiterun upper lights have a 4.07-unit sill. The offset
        // glazing already occupies the rear .91 units of that depth.
        const float ledgeDepth=p.gallery ? 9.f : p.diamond ? (p.u1-p.u0<.5f ? 3.16f : 3.1f) : 4.1f;
        const float reach=std::min(ledge ? 1.45f : ledgeDepth,p.width*(ledge ? .075f : .34f));
        for(unsigned i=0;i<=sections;++i) {
            const float t=float(i)/sections;
            const float x=std::lerp(inset,1.f-inset,t);
            const float u=std::lerp(p.u1,p.u0,x);
            const float edge=std::min(t,1.f-t);
            const float tip=std::min(1.f,20.f*edge);
            // The gallery opening leaves two units of jamb on either side.
            // Let the drift run up to the frame, tapering the toe first.
            const float taper=p.gallery ? std::sqrt(std::min(1.f,edge*8.f)) : tip;
            const float along=p.gallery ? (p.width+3.6f)*x-1.8f : p.width*x;
            const float ridge=crest(u,p.seed);
            // Fill the recess before raising the crest. The back follows
            // the pane while the toe and skirt stay on the actual stone.
            const float pack=std::min(1.f,amount/.09f);
            const float bed=(sill-floor)*pack*pack*(3.f-2.f*pack);
            const float h=bed*(p.gallery ? 1.f : tip)+height*ridge*(ledge ? .37f : 1.f)*tip;
            const float toe=std::clamp(.50f+.38f*ridge+.14f*std::sin(35.f*u+p.seed)
                +.067f*std::sin(86.f*u-p.seed)+.046f*std::sin(192.f*u),.28f,1.05f);
            const float depth=taper*reach*std::sqrt(amount)*toe;
            for(unsigned j=0;j<ribs;++j) {
                const auto& a=profile[j];
                const float irregular=.085f*std::sin(u*79.f+p.seed+5.f*a.depth)
                    +.066f*std::sin(142.f*u+9.f*a.depth-p.seed);
                const float rise=a.rise+irregular*(4.f*a.depth*(1.f-a.depth))*std::max(0.f,a.rise);
                // Cross the glass plane slightly at the back. The glass
                // clips the buried edge, even when seen at a grazing angle.
                const float z=std::lerp(-std::min(.04f,.08f*depth),depth,a.depth);
                next[j]={along,floor+h*rise,z,x*p.width,float(j)};
            }
            if(i) {
                if(count) {push(last);push(prior[0]);}
                for(unsigned j=0;j<ribs;++j) {push(prior[j]);push(next[j]);}
            }
            prior=next;
        }
    }
    return count;
}
}
