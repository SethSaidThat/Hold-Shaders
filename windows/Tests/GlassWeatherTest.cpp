// Compile with C++20 and assertions enabled. No game runtime needed.
#include "../Live/src/Portal/GlassWeather.h"
#include "../Live/src/Portal/SillSnow.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>

using namespace GlassWeather;

namespace {
const auto light=measure(true,false,1,25.f/255,0,.2f,.75f);
const auto storm=measure(true,false,2,50.f/255,.5f,.1f,.8f);
const auto flurry=measure(false,true,1,.4f,0,.3f,.5f);
const auto blizzard=measure(false,true,6,178.f/255,0,.15f,.6f);

void weather() {
    assert(light.rain>0 && light.rain<storm.rain && storm.rain>.9f);
    assert(flurry.snow>0 && flurry.snow<blizzard.snow && blizzard.snow>.98f);
    assert(measure(true,false,0,1,1,0,1).rain==0);
    assert(measure(false,true,-1,.2f,0,0,1).snow>0);
    assert(blend({},light,.15f).rain==0);
    assert(blend(light,{},.80f).rain==0);
    assert(blend(light,storm,.4f).rain>light.rain);
    assert(blend(storm,blizzard,.4f).snow>0 && blend(storm,blizzard,.4f).rain>0);
}

void rainAndSnow() {
    History h;
    Glass g;
    const auto step=[&](Front f,float air,float dt) {
        h.advance(f,dt);
        g.advance(f,air,0,1,dt);
    };
    for(int i=0;i<360;++i) step(storm,5,1.f/60);
    assert(h.wet>.9f && h.rain>.9f && g.bank==0 && g.rime==0);
    assert(coat(h,g,0,0).drops==0 && coat(h,g,0,0).water==0);
    assert(coat(h,g,.34f,.43f).water<coat(h,g,.91f,.94f).water);
    const auto old=h;
    const auto temperature=g.temperature;
    step(blizzard,-8,0.f);
    assert(old.seconds==h.seconds && old.wet==h.wet && old.rainTime==h.rainTime);
    assert(old.snowTime==h.snowTime && g.temperature==temperature && g.bank==0);
    for(int i=0;i<240;++i) step({},5,1.f/60);
    assert(h.rain<.01f && h.wet>.4f);
    for(int i=0;i<1500;++i) step(blizzard,-10,1.f/60);
    auto protectedPane=coat(h,g,0,0);
    auto outside=coat(h,g,1,1);
    assert(protectedPane.drift==0 && protectedPane.water==0 && protectedPane.frost<.25f);
    assert(outside.frost>.97f && outside.drift>.97f && outside.water==0);
    for(int i=0;i<1800;++i) step({},8,.1f);
    assert(g.bank==0 && g.rime==0 && g.runoff==0 && h.wet==0);
}

void frameRates() {
    History slow,fast;
    Glass low,high;
    for(int i=0;i<200;++i) {
        slow.advance(blizzard,1.f/20);
        low.advance(blizzard,-5,0,1,1.f/20);
    }
    for(int i=0;i<1440;++i) {
        fast.advance(blizzard,1.f/144);
        high.advance(blizzard,-5,0,1,1.f/144);
    }
    assert(std::abs(low.bank-high.bank)<.0001f && std::abs(low.rime-high.rime)<.0001f);
    assert(std::abs(slow.snow-fast.snow)<.0001f && std::abs(slow.wind-fast.wind)<.0001f);
}

float beamAt(const Horizon& mask,float azimuth,float altitude) {
    const float radians=std::numbers::pi_v<float>/180;
    const float flat=std::cos(altitude*radians);
    return mask.beam(flat*std::cos(azimuth*radians),flat*std::sin(azimuth*radians),
                     std::sin(altitude*radians));
}

void solarGeometry() {
    Horizon grid;
    std::string text(grid.visible.size(),'0');
    assert(!grid.decode("") && !grid.decode(text+"0"));
    text[4*Horizon::cols+8]='?';
    assert(!grid.decode(text));
    text[4*Horizon::cols+8]='F';
    assert(grid.decode(text));
    // One fully lit bin at 30 degrees above a ray normal to the facade.
    assert(std::abs(beamAt(grid,0,30)-std::sqrt(.75f))<.0001f);
    const float middle=beamAt(grid,5.625f,33.75f);
    const float rad=std::numbers::pi_v<float>/180;
    assert(std::abs(middle-.25f*std::cos(5.625f*rad)*std::cos(33.75f*rad))<.0001f);
    assert(grid.decode(std::string(grid.visible.size(),'F')));
    assert(beamAt(grid,180,30)==0 && beamAt(grid,0,-15)==0 && grid.beam(0,1,.5f)==0);
    assert(dayStrength(0,6,18)==0 && dayStrength(12,6,18)==1);
    assert(dayStrength(6,6,18)==0 && dayStrength(18,6,18)==0);
    assert(std::abs(dayStrength(6.875f,6,18)-.5f)<.0001f);
}

Horizon marketMask(const std::string& ref) {
    const auto root=std::filesystem::path(__FILE__).parent_path().parent_path();
    std::ifstream table(root/"Generated"/"Sun.tsv");
    assert(table);
    const auto prefix="000165B3\t"+ref+"\t";
    for(std::string line;std::getline(table,line);) {
        if(!line.starts_with(prefix)) continue;
        if(line.back()=='\r') line.pop_back();
        Horizon result;
        assert(result.decode(line.substr(line.rfind('\t')+1)));
        return result;
    }
    assert(false && "Missing market window in Sun.tsv");
    return {};
}

void freezeAndThaw() {
    const auto lower=marketMask("0005D210");
    const auto upper=marketMask("0005D60D");
    // The same sun lights the transom but the porch shades the lower window.
    const float shade=beamAt(lower,0,45), sun=beamAt(upper,0,45);
    assert(shade==0 && sun>.7f);
    assert(beamAt(lower,33.75f,15)>.45f && beamAt(lower,-33.75f,15)==0);
    Glass frozen;
    for(int i=0;i<300;++i) frozen.advance(blizzard,-2,0,1,.1f);
    assert(frozen.bank>.99f && frozen.rime>.99f);
    auto night=frozen, underRoof=frozen, exposed=frozen, warm=frozen, rainy=frozen, sheltered=frozen;
    for(int i=0;i<3600;++i) night.advance({},-8,sun*dayStrength(2,6,18),0,.1f);
    assert(night.bank==frozen.bank && night.rime==frozen.rime && night.runoff==0);
    for(int i=0;i<120;++i) {
        underRoof.advance({},-2,shade,0,.1f);
        exposed.advance({},-2,sun,0,.1f);
        warm.advance({},5,0,0,.1f);
        rainy.advance(Front{1},5,0,1,.1f);
        sheltered.advance(Front{1},5,0,0,.1f);
    }
    assert(underRoof.temperature<0 && underRoof.bank==frozen.bank && underRoof.runoff==0);
    assert(exposed.temperature>0 && exposed.bank<underRoof.bank && exposed.rime<exposed.bank);
    assert(exposed.runoff>0 && coat({},exposed,0,1).water>0);
    assert(warm.bank<frozen.bank && warm.runoff>0 && warm.rime<warm.bank);
    assert(rainy.bank<warm.bank && rainy.rime<warm.rime && sheltered.bank==warm.bank);
}

void summerStorm() {
    const float clear=airTemperature(6,15,-8380,-3276,1,{});
    const float snow=airTemperature(6,15,-8380,-3276,0,blizzard,4);
    assert(clear>0 && snow<0);
    assert(airTemperature(6,15,-8380,-3276,1,{},4)>clear);
    assert(airTemperature(6,15,-8380,-3276,1,{},-4)<clear);
    assert(airTemperature(0,3,-8380,-3276,1,{})<0);
    assert(airTemperature(6,15,110000,20000,1,{})<clear);
    Glass g;
    g.advance(blizzard,snow,0,1,1);
    assert(g.bank>0 && g.rime>0);
}
}

void ledgeGeometry() {
    using namespace SillSnow;
    Opening pane{21.7f,28.2f,49.f,.36f,.64f,4.53f,0.f,false,true};
    std::array<Vertex,capacity> verts{};
    auto measure=[&] {
        unsigned n=0;
        auto count=build(pane,[&](const Vertex& v) {
            assert(n<verts.size());
            const float jamb=pane.gallery ? 2.f : 0.f;
            assert(v.x>=-jamb && v.x<=pane.width+jamb && v.y>=-4.5f && v.y<pane.height);
            assert(v.z>=-.041f && v.z<10 && std::isfinite(v.curve));
            verts[n++]=v;
        });
        assert(n==count);
        return count;
    };
    assert(measure()==0);
    pane.drift=1.f;
    const auto one=measure();
    assert(one==capacity/2-2);
    const auto maximum=[&](float Vertex::*member) {
        float hi=0.f;
        for(unsigned i=0;i<one;++i) hi=std::max(hi,verts[i].*member);
        return hi;
    };
    const float tall=maximum(&Vertex::y),deep=maximum(&Vertex::z);
    assert(tall>1.f && tall<5.f && deep>1.7f && deep<3.4f);
    assert(verts[10*2+1].y<-.9f);
    pane.drift=.25f;
    assert(measure()==one && maximum(&Vertex::y)<tall && maximum(&Vertex::z)<deep);
    pane={29.36f,147.41f,211.f,0.f,1.f,1.42f,1.f,false,true};
    const unsigned both=measure();
    assert(both==capacity-2);
    for(unsigned i=2;i<both;++i) {
        const auto& a=verts[i-2];const auto& b=verts[i-1];const auto& c=verts[i];
        const auto same=[](Vertex u,Vertex v) {return u.x==v.x && u.y==v.y && u.z==v.z;};
        if(same(a,b)||same(b,c)) continue;
        assert(std::abs(c.y-a.y)<25.f && std::abs(b.y-a.y)<25.f);
    }
    pane={44,40,40,0,1,2.7f,.7f,true,false};
    assert(measure()==both);
    for(unsigned i=0;i<both;++i)
        assert(verts[i].x>=.068f*pane.width && verts[i].x<=.933f*pane.width);
    pane.sash=false;
    assert(measure()==one);

    // With the full-height glass, the bottom of the pane is already
    // on the wooden sill. The rear overlaps the glass only very slightly.
    for(unsigned cell:{0x165ACu,0x165ADu,0x165AEu}) {
        for(float width:{60.543f,60.546f}) {
            pane={width,35.692642f,37.25f,0,1,1.4f,1.f,false,true,false,
                  fullShackPane(cell,0x21EB2u,width,35.692642f)};
            assert(pane.fullShack);
            for(float drift:{.14f,.5f,1.f}) {
                pane.drift=drift;
                assert(measure()==one);
                assert(std::abs(verts[0].y+.09f)<.001f);
                for(unsigned i=1;i<sections;++i) {
                    const auto back=(i-1)*(2*ribs+2)+1;
                    assert(verts[back].z<0 && verts[back].y>0);
                    assert(verts[back+16].z>0 && verts[back+16].z<3.26f);
                    assert(verts[back+18].y<0);
                }
            }
        }
    }
    assert(!fullShackPane(0x165ADu,0x21EB2u,57.043f,33.292642f));
    assert(!fullShackPane(0x165ADu,0x21EB3u,60.543f,35.692642f));
    assert(!fullShackPane(0x165AFu,0x21EB2u,60.543f,35.692642f));
    pane={57.043f,33.292642f,37.25f,0,1,1.4f,1.f,false,true};
    assert(measure()==one && std::abs(verts[0].y+1.29f)<.001f);

    for(float height:{58.f,122.f}) {
        pane={60,height,height,0,1,1.4f,.326f,false,false,true};
        for(float amount:{.14f,.326f,1.f}) {
            pane.drift=amount;
            assert(measure()==one);
            for(unsigned i=1;i<sections;++i) {
                const auto start=(i-1)*(2*ribs+2)+1;
                const auto& back=verts[start];
                const auto& toe=verts[start+16];
                const auto& skirt=verts[start+18];
                assert(back.z<0 && verts[start+2].z>0);
                assert(verts[start+20].y < -3.f && skirt.y < -3.f);
                assert(toe.z>0 && toe.z<10.f);
                assert(back.y>0);
            }
        }
    }
}

int main() {
    ledgeGeometry();
    weather();
    rainAndSnow();
    frameRates();
    solarGeometry();
    freezeAndThaw();
    summerStorm();
}
