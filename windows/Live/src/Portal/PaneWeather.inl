// SPDX-License-Identifier: GPL-3.0-or-later
// Included inside LiveViews, whose renderer only runs on the submission thread.
struct Exposure {
    float rain{}, snow{};
    ID owner{};
    std::array<ID,6> blockers{};
    GlassWeather::Horizon shade{};
    bool mapped{};
    using Key=WindowTables::PaneKey;
    static Key key(ID cell,ID ref,Point p) {
        return WindowTables::paneKey(cell,ref,p);
    }
    static auto load(const WindowTables::Layers& layers) {
        std::map<Key,Exposure> all;
        for(const auto& layer:layers) {
            WindowTables::Rows rows(layer,WindowTables::shelter);
            while(rows.next()) {
                ID cell{},ref{};
                Point center{};
                float rain{},snow{};
                if (!(rows.row>>std::hex>>cell>>ref>>std::dec>>center.x>>center.y>>center.z>>rain>>snow) ||
                    !(center.Length()<600000.f) || !(rain>=0 && rain<=1 && snow>=0 && snow<=1)) continue;
                const auto id=key(cell,ref,center);
                if(!layers.includes(layer,id)) continue;
                auto& s=all[id];
                s.rain=rain;
                s.snow=snow;
            }
        }
        for(const auto& layer:layers) {
            WindowTables::Rows rows(layer,WindowTables::sun);
            while(rows.next()) {
                ID cell{},ref{};
                Point center{};
                std::string mask;
                if (!(rows.row>>std::hex>>cell>>ref>>std::dec>>center.x>>center.y>>center.z>>mask) ||
                    !(center.Length()<600000.f)) continue;
                const auto id=key(cell,ref,center);
                if(!layers.includes(layer,id)) continue;
                auto hit=all.find(id);
                if (hit!=all.end() && hit->second.shade.decode(mask)) hit->second.mapped=true;
            }
            WindowTables::Rows guards(layer,WindowTables::guards);
            while(guards.next()) {
                ID cell{},ref{},owner{};
                std::array<ID,6> blockers{};
                Point center{};
                if (!(guards.row>>std::hex>>cell>>ref>>std::dec>>center.x>>center.y>>center.z>>
                    std::hex>>owner>>blockers[0]>>blockers[1]>>blockers[2]>>
                    blockers[3]>>blockers[4]>>blockers[5]) || !(center.Length()<600000.f)) continue;
                const auto id=key(cell,ref,center);
                if(!layers.includes(layer,id)) continue;
                auto hit=all.find(id);
                if(hit==all.end()) continue;
                const auto& masters=WindowForms::files();
                if(masters.owns(3,cell) && (!masters.owns(3,owner) ||
                    std::ranges::any_of(blockers,[&](ID id){return id && !masters.owns(3,id);}))) continue;
                hit->second.owner=owner;
                hit->second.blockers=blockers;
            }
        }
        return all;
    }
};
inline GlassWeather::Front readWeather(RE::TESWeather* w) {
    if (!w) return {};
    w=Portal::StreetWeather::Outdoor(w);
    if (!w) return {};
    const auto& d=w->data;
    using Flag=RE::TESWeather::WeatherDataFlag;
    bool wet=d.flags.any(Flag::kRainy), cold=d.flags.any(Flag::kSnow);
    float count=-1.f;
    if (auto* precip=w->precipitationData) {
        using Key=RE::BGSShaderParticleGeometryData::DataID;
        const auto n=precip->GetRuntimeData().data.size();
        if (n>static_cast<unsigned>(Key::kParticleDensity))
            count=precip->GetSettingValue(Key::kParticleDensity).f;
        if (n>static_cast<unsigned>(Key::kParticleType)) {
            const auto kind=precip->GetSettingValue(Key::kParticleType).i;
            wet=wet && kind==0;
            cold=cold && kind==1;
        }
    }
    constexpr float factor=1.f/255.f;
    return GlassWeather::measure(wet,cold,count,d.windSpeed*factor,
        d.thunderLightningFrequency*factor,d.precipitationBeginFadeIn*factor,d.precipitationEndFadeOut*factor);
}
// Weather records can specify bright scene colours even in a blizzard.
// Glare describes how much direct sun reaches the street through the cloud.
inline float clearSky(RE::TESWeather* weather) {
    if (!weather) return 0.f;
    auto* w=Portal::StreetWeather::Outdoor(weather);
    if (!w) return 0.f;
    using Flag=RE::TESWeather::WeatherDataFlag;
    if (w->data.flags.any(Flag::kSnow,Flag::kRainy)) return 0.f;
    const float glare=GlassWeather::unit(w->data.sunGlare/191.f);
    return w->data.flags.any(Flag::kCloudy) ? glare*.4f : glare;
}

struct Storm {
    GlassWeather::History history;
    GlassWeather::Front target;
    ID weather{};
    float windX{},windY{},daylight{1.f},hour{},clarity{},light{},pending{},days{-1.f};
    unsigned month{},generation{};
    Point sun{};
    std::chrono::steady_clock::time_point last{};
    float tick() {
        const auto now=std::chrono::steady_clock::now();
        const float dt=std::clamp(std::chrono::duration<float>(now-last).count(),0.f,.20f);
        last=now;
        auto* sky=RE::Sky::GetSingleton();
        auto* calendar=RE::Calendar::GetSingleton();
        if (!sky || !sky->currentWeather || !calendar || !calendar->gameHour ||
           (RE::UI::GetSingleton() && RE::UI::GetSingleton()->GameIsPaused())) return 0.f;
        const float date=calendar->GetDaysPassed();
        if (date<days-.001f) {
            // Do not carry a future storm into an earlier save.
            ++generation;
            history={}; pending=windX=windY=0.f;
        }
        days=date;
        weather=sky->currentWeather->GetFormID();
        const auto current=readWeather(sky->currentWeather);
        target=sky->lastWeather ? GlassWeather::blend(readWeather(sky->lastWeather),current,sky->currentWeatherPct) : current;
        if (std::isfinite(sky->windAngle)) {
            const float speed=history.wind*54.f;
            windX+=dt*speed*std::cos(sky->windAngle);
            windY+=dt*speed*std::sin(sky->windAngle);
        }
        history.advance(target,dt);
        pending+=dt;
        if (pending<.125f) return 0.f;
        const float step=pending;
        pending=0.f;
        hour=calendar->GetHour();
        month=calendar->GetMonth();
        const float rise=.5f*(sky->GetSunriseBegin()+sky->GetSunriseEnd());
        const float set=.5f*(sky->GetSunsetBegin()+sky->GetSunsetEnd());
        const float day=GlassWeather::dayStrength(hour,rise,set);
        const float skyGlow=GlassWeather::unit((7.65f-std::abs(hour-12.5f))*.42f);
        daylight=.34f+.66f*skyGlow*skyGlow*(3.f-2.f*skyGlow);
        clarity=clearSky(sky->currentWeather);
        if(sky->lastWeather)
            clarity=std::lerp(clearSky(sky->lastWeather),clarity,GlassWeather::unit(sky->currentWeatherPct));
        light=day*clarity;
        sun=light>0.f ? OutdoorSunDirection()*-1.f : Point{};
        return step;
    }
};
thread_local Storm storm;
