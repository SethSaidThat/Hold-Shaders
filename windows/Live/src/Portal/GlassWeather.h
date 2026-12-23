// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <array>
#include <string_view>

// No game objects are retained here. Air and precipitation are shared.
// Every window keeps its own glass temperature and deposits.
namespace GlassWeather {
inline float unit(float x) { return std::isfinite(x) ? std::clamp(x,0.f,1.f) : 0.f; }

struct Front {
    float rain{}, snow{}, wind{}, begin{}, end{1.f};
};

inline Front measure(bool rain, bool snow, float particles, float wind, float thunder,
                     float first, float last) {
    const float w=unit(wind);
    // Vanilla overcast and storm presets use 1 and 2 for rain, 3 and 6 for snow.
    // Missing density is different from an explicitly empty emitter.
    const float r=particles<0.f ? .43f : unit(particles*.5f);
    const float s=particles<0.f ? .43f : unit(particles/6.f);
    return {
        rain && r>0 ? unit(.77f*r+.15f*unit(w*5.f)+.08f*unit(thunder*4.f)) : 0.f,
        snow && s>0 ? unit(.78f*s+.22f*unit(w*1.5f)) : 0.f,
        w,unit(first)*.999f,.001f+unit(last)*.999f
    };
}

inline Front blend(Front a,Front b,float t) {
    t=unit(t);
    const auto curve=[&](float from,float to) {
        if (from>0 && to>0) return std::lerp(from,to,t);
        return from*unit(1.f-t/std::max(.001f,a.end))+
               to*unit((t-b.begin)/std::max(.001f,1.f-b.begin));
    };
    return {curve(a.rain,b.rain),curve(a.snow,b.snow),std::lerp(a.wind,b.wind,t)};
}

inline float follow(float a,float target,float dt,float rise,float fall) {
    const float t=target>a ? rise : fall;
    const float v=std::lerp(a,target,1.f-std::exp(-dt/t));
    return v<.0005f && target==0 ? 0.f : v;
}
struct History {
    float rain{},snow{},wet{},wind{},seconds{},rainTime{},snowTime{};
    void advance(Front f,float dt) {
        if (!(dt>0)) return;
        rain=follow(rain,f.rain,dt,.50f,.78f);
        snow=follow(snow,f.snow,dt,.70f,.86f);
        wind=follow(wind,f.wind,dt,1.4f,1.8f);
        wet=follow(wet,f.rain,dt,2.1f,f.snow>.1f?3.2f:8.f);
        seconds+=dt;
        // Integrating velocity avoids jumping drops when a front changes.
        rainTime+=dt*(.68f+.58f*rain+.38f*wind);
        snowTime+=dt*(.53f+.49f*snow+.30f*wind);
    }
};
// Fractions of each opening that can see the sky. Rows ascend from horizon
// to zenith. Columns turn from the negative to the positive wall tangent.
struct Horizon {
    static constexpr int cols=17,rows=13;
    std::array<unsigned char,cols*rows> visible{};
    bool decode(std::string_view s) {
        if(s.size()!=visible.size() || s.find_first_not_of("0123456789ABCDEF")!=s.npos)
            return false;
        for(size_t i=0;i<s.size();++i)
            visible[i]=static_cast<unsigned char>(s[i]<'A'?s[i]-'0':s[i]-'A'+10);
        return true;
    }
    float beam(float facing,float tangent,float up) const {
        if(!(facing>0 && up>0) || !std::isfinite(tangent)) return 0;
        constexpr float halfPi=1.570796327f;
        const float x=unit(.5f+.5f*std::atan2(tangent,facing)/halfPi)*(cols-1);
        const float y=unit(std::asin(unit(up))/halfPi)*(rows-1);
        const int i=std::min(int(x),cols-2), j=std::min(int(y),rows-2);
        const auto sample=[&](int row) {
            const int k=row*cols+i;
            return std::lerp(float(visible[k]),float(visible[k+1]),x-i);
        };
        return unit(facing)*std::lerp(sample(j),sample(j+1),y-j)/15.f;
    }
};

inline float dayStrength(float hour,float rise,float set) {
    if(!(rise<set && hour>rise && hour<set)) return 0.f;
    const float x=unit(std::min(hour-rise,set-hour)/1.75f);
    return x*x*(3.f-2.f*x);
}

// Estimated outside air in degrees C. Indoor player warmth is unrelated
// to the street. Use the linked facade's coordinates, never the room origin.
inline float airTemperature(unsigned month,float hour,float north,float height,
                            float clear,Front f,float region=0.f) {
    constexpr float seasonal[]={-9,-7,-4,0,3,5,6,4,1,-2,-5,-8};
    const float coast=std::clamp((north-5000.f)/105000.f,-.32f,1.f);
    const float elevation=std::clamp((height+3500.f)/5000.f,0.f,5.f);
    const float cycle=-std::cos((hour-3.f)*.261799388f);
    float air=seasonal[month%12]+1.f+region-2.f*coast-elevation+
              cycle*(4.f+2.f*unit(clear))-1.5f*(1.f-unit(clear));
    // Precipitation also carries information about the air mass, even if
    // an unusual weather mod sends a snowstorm through town in summer.
    air=std::lerp(air,std::max(air-2.f,1.f+2.f*f.rain),unit(5.f*f.rain));
    return std::lerp(air,std::min(air,-1.f-6.f*f.snow),unit(8.f*f.snow));
}

struct Glass {
    float temperature{},bank{},rime{},runoff{};
    bool ready{};
    void advance(Front f,float air,float sun,float rainExposure,float dt) {
        if(!(dt>0) || !std::isfinite(air)) return;
        const float rain=f.rain*unit(rainExposure);
        const float target=air+15.f*unit(sun)/(1.f+.55f*f.wind);
        if(!ready) {temperature=air;ready=true;}
        const float transfer=.25f+.16f*f.wind+.48f*rain;
        temperature=std::lerp(temperature,target,1.f-std::exp(-dt*transfer));
        // Losing the supply of flakes must never clear a frozen window.
        if(temperature<=0.f) {
            if(f.snow>bank) bank=follow(bank,f.snow,dt,5.8f,5.8f);
            if(f.snow>rime) rime=follow(rime,f.snow,dt,4.9f,4.9f);
            runoff=follow(runoff,0.f,dt,2.f,2.f);
            return;
        }
        // Sill snow outlasts the thin crystalline edge. Water left by the
        // thaw drains away even when no new drops are hitting the glass.
        const float heat=temperature*(1.f+.95f*rain)+rain*6.f;
        const float before=.55f*bank+.45f*rime;
        bank=follow(bank,0.f,dt,68.f/heat,68.f/heat);
        rime=follow(rime,0.f,dt,48.f/heat,48.f/heat);
        const float melted=std::max(0.f,before-(.55f*bank+.45f*rime));
        runoff=unit(follow(runoff,0.f,dt,4.5f,4.5f)+1.35f*melted);
    }
};
struct Surface {
    float drops{},snow{},water{},drift{},frost{};
};
inline Surface coat(const History& h,const Glass& g,float rain,float snow) {
    rain=unit(rain); snow=unit(snow);
    return {rain*h.rain,snow*h.snow,std::max(rain*h.wet,snow*g.runoff),snow*g.bank,
            (.21f+.79f*std::sqrt(snow))*g.rime};
}
}
