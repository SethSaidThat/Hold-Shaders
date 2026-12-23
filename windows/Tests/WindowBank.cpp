// SPDX-License-Identifier: GPL-3.0-or-later
// WindowBank.py compiles this translation unit against the actual Live headers.
// WINDOWS_NG_PORTABLE excludes Direct3D. RE stubs supply only the types and
// plugin indices needed to load CPU-side tables. No game objects are queried.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define WINDOWS_NG_PORTABLE
#define WINDOWS_ONLY 1
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <sstream>
#include <string>
#include <string_view>
#include <ranges>
#include <vector>
#include <cassert>
#include "Portal/GlassWeather.h"
namespace logger {
template <class... T> void info(const char* s, T&&...) { std::cerr << "[I] " << s << '\n'; }
template <class... T> void warn(const char* s, T&&...) { std::cerr << "[W] " << s << '\n'; }
template <class... T> void error(const char* s, T&&...) { std::cerr << "[E] " << s << '\n'; }
} // namespace logger
#define SEAMLESS_ASSERT assert
#include "Paths.h"

namespace RE {
using FormID = uint32_t;
struct NiPoint3 {
    float x{}, y{}, z{};
    NiPoint3 operator-(const NiPoint3& q) const { return {x - q.x, y - q.y, z - q.z}; }
    NiPoint3 operator+(const NiPoint3& q) const { return {x + q.x, y + q.y, z + q.z}; }
    NiPoint3 operator*(float f) const { return {x * f, y * f, z * f}; }
    NiPoint3& operator+=(const NiPoint3& q) {
        *this = *this + q;
        return *this;
    }
    float Dot(const NiPoint3& q) const { return x * q.x + y * q.y + z * q.z; }
    float SqrLength() const { return Dot(*this); }
    float Length() const { return std::sqrt(SqrLength()); }
    float Unitize() {
        float n = Length();
        if (n > 0)
            *this = *this * (1.f / n);
        return n;
    }
};
struct NiMatrix3 {
    NiPoint3 row[3];
    NiMatrix3(NiPoint3 a = {1, 0, 0}, NiPoint3 b = {0, 1, 0}, NiPoint3 c = {0, 0, 1}) : row{a, b, c} {}
    NiPoint3 operator*(const NiPoint3& q) const { return {row[0].Dot(q), row[1].Dot(q), row[2].Dot(q)}; }
};
struct NiTransform {
    NiMatrix3 rotate{};
    NiPoint3 translate{};
    float scale = 1;
    NiPoint3 operator*(const NiPoint3& q) const { return (rotate * q) * scale + translate; }
};

// The table prefix deliberately differs from each loaded mod index.
struct TESDataHandler {
    static inline bool wsuLoaded{}, wsuLight{};
    static TESDataHandler* GetSingleton() {
        static TESDataHandler d;
        return &d;
    }
    std::optional<uint8_t> GetLoadedModIndex(std::string_view s) const {
        std::string name(s);
        if (wsuLoaded && !_stricmp("Window Shadows Ultimate.esp", name.c_str()))
            return 0xE8;
        static constexpr std::pair<const char*, unsigned> names[] = {
            {"Skyrim.esm", 0},     {"Update.esm", 1},
            {"Dawnguard.esm", 2},  {"HearthFires.esm", 3},
            {"Dragonborn.esm", 4}, {"Example.esp", 0x35},
            {"JK's College of Winterhold.esp", 0x44}, {"Eli_Breezehome.esp", 0x79},
            {"Other.esm", 0x87},   {"House With Spaces.esp", 0x29}};
        for (auto [n, i] : names)
            if (_stricmp(n, name.c_str()) == 0)
                return static_cast<uint8_t>(i);
        return {};
    }
    std::optional<uint16_t> GetLoadedLightModIndex(std::string_view s) const {
        std::string name(s);
        if (wsuLight && !_stricmp("Window Shadows Ultimate.esp", name.c_str()))
            return 0x001;
        if (!_stricmp("Light.esp", name.c_str()))
            return 0x45a;
        if (!_stricmp("Listed.esl", name.c_str()))
            return 0;
        return {};
    }
    FormID LookupFormID(FormID local, std::string_view s) const {
        if (auto slot = GetLoadedModIndex(s))
            return (FormID(*slot) << 24) + local;
        if (auto slot = GetLoadedLightModIndex(s))
            return 0xfe000000u + (FormID(*slot) << 12) + local;
        return 0;
    }
};

// Weather accessors are inactive while constructing Bank.
struct BGSShaderParticleGeometryData {
    enum DataID { kParticleDensity, kParticleType };
    std::array<int, 2> data{};
    auto& GetRuntimeData() { return *this; }
    struct Value {
        float f;
        int i;
    };
    Value GetSettingValue(DataID) { return {}; }
};
struct TESWeather {
    enum class WeatherDataFlag { kRainy, kSnow, kCloudy };
    struct Data {
        struct Flags {
            template <class... T> bool any(T...) const { return false; }
        } flags;
        unsigned windSpeed{}, thunderLightningFrequency{}, precipitationBeginFadeIn{},
            precipitationEndFadeOut{}, sunGlare{};
    } data;
    BGSShaderParticleGeometryData* precipitationData{};
    FormID GetFormID() const { return 1; }
};
struct TESObjectCELL {};
struct Sky {
    float GetSunriseBegin() { return 0; }
    float GetSunriseEnd() { return 0; }
    float GetSunsetBegin() { return 0; }
    float GetSunsetEnd() { return 0; }
    static Sky* GetSingleton() { return nullptr; }
    TESWeather *currentWeather{}, *lastWeather{};
    float currentWeatherPct{}, windAngle{};
};
struct Calendar {
    static Calendar* GetSingleton() { return nullptr; }
    int gameHour{};
    float GetDaysPassed() { return 0; }
    float GetHour() { return 0; }
    float GetMonth() { return 0; }
};
struct UI {
    static UI* GetSingleton() { return nullptr; }
    bool GameIsPaused() { return false; }
};
struct TESForm {
    template <class T> static T* LookupByID(FormID id) {
        return T::fixture && id==T::fixture->GetFormID() ? T::fixture : nullptr;
    }
};
enum class FormType { Static };
struct TESFile {
    std::string_view name;
    std::string_view GetFilename() const { return name; }
};
struct TESBoundObject {
    static inline TESBoundObject* fixture{};
    FormID id{};
    const char* mesh{};
    TESFile* file{};
    TESFile* GetFile(int) { return file; }
    struct Point { short x{}, y{}, z{}; };
    struct { Point boundMin, boundMax; } boundData;
    bool Is(FormType) { return true; }
    template<class T> T* As() { return this; }
    FormID GetFormID() { return id; }
    const char* GetModel() { return mesh; }
};
using TESObjectSTAT = TESBoundObject;
struct TESObjectREFR {
    static inline TESObjectREFR* fixture{};
    FormID id{};
    TESBoundObject* base{};
    TESObjectREFR* parent{};
    NiPoint3 pos{}, angle{};
    float scale{1};
    bool off{};
    TESObjectREFR* world{};
    bool IsDisabled() const { return off; }
    TESBoundObject* GetBaseObject() { return base; }
    TESObjectREFR* GetParentCell() { return parent; }
    TESObjectREFR* GetWorldspace() { return world; }
    FormID GetFormID() { return id; }
    bool Get3D() { return base!=nullptr; }
    NiPoint3 GetPosition() { return pos; }
    NiPoint3 GetAngle() { return angle; }
    float GetScale() { return scale; }
};
} // namespace RE
namespace Portal::StreetWeather {
RE::TESWeather* Outdoor(RE::TESWeather* w) { return w; }
} // namespace Portal::StreetWeather
RE::NiPoint3 OutdoorSunDirection() { return {}; }
#if __has_include("Portal/WhiterunGlass.h")
#include "Portal/WhiterunGlass.h"
#endif
#include "Portal/WindowForms.h"
#if __has_include("Portal/WindowTables.h")
#include "Portal/WindowTables.h"
#endif
#include "Portal/LiveViews.inl"

#define CHECK(x)                                                                                            \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << "assertion failed at line " << __LINE__ << " " << #x << "\n";                       \
            return 73;                                                                                       \
        }                                                                                                    \
    } while (false)

#ifndef WINDOWS_NG_FIXTURE_ONLY
#ifndef WINDOWS_NG_PREVIOUS
// Survey rectangles include painted trim on these models. Keep the measured
// glass bounds distinct from the original dimensions used to pair the views.
struct FrameFit {
    float w, h, span, height, peak;
    bool matches(const LiveViews::Pane& p) const {
        return std::abs(p.width-w)<.01f && std::abs(p.height-h)<.01f &&
               std::abs(p.glassWidth()-span)<.001f && std::abs(p.glassHeight()-height)<.001f &&
               std::abs(p.arch.lift+height*.5f-peak)<.001f;
    }
};

static constexpr FrameFit insetFits[] = {
    {26.3f,45.60f,25.94f,45.2f,22.72f}, {26.3f,45.51f,25.94f,45.2f,22.72f},
    {26.3f,45.56f,25.94f,45.2f,22.72f}, {26.3f,45.66f,25.94f,45.2f,22.72f},
    {26.3f,45.71f,25.94f,45.2f,22.72f}, {58.4565f,127.36f,58.1f,126.96f,63.58f},
    {74.5f,178.f,74.26f,177.9f,89.2f}, {18.21f,33.79f,18.05f,33.4f,16.78f},
    {18.21f,33.68f,18.05f,33.4f,16.78f}, {19.34f,33.67f,19.21f,33.20f,16.654f},
    {19.34f,33.65f,19.21f,33.20f,16.654f}, {43.0733f,92.6389f,42.65f,92.22f,46.22f},
    {23.99f,41.31f,23.79f,40.82f,20.48f}, {23.99f,41.18f,23.79f,40.82f,20.48f},
    {25.47f,41.16f,25.25f,40.82f,20.48f}, {41.275f,91.2397f,41.05f,90.96f,45.58f},
    {43.76f,70.7f,43.5f,70.3f,35.30f}, {41.21f,70.73f,41.09f,70.3f,35.30f},
    {41.21f,70.97f,41.09f,70.3f,35.43f}, {22.26f,41.18f,22.08f,40.82f,20.48f},
    {22.26f,41.31f,22.08f,40.82f,20.48f}, {23.64f,41.16f,23.44f,40.82f,20.48f},
    {25.3f,47.66f,25.08f,47.23f,23.70f}, {28.43f,47.66f,28.2f,47.23f,23.70f},
    {25.09f,43.8f,24.8f,43.44f,21.86f}, {70.4f,111.19f,58.2f,94.8f,48.7f},
    {28.71f,48.14f,28.48f,47.7f,23.93f}, {88.f,151.51f,87.9f,151.12f,75.68f},
    {92.f,220.f,91.94f,219.8f,110.24f}, {48.4f,107.58f,48.2f,106.9f,53.63f}
};

// These six exterior crowns lie just below the surveyed half-height.
// No other reference or replacement shell may inherit a negative lift.
struct InsetCrown {
    RE::FormID cell, ref, shell, model, roomModel;
    FrameFit bounds;
};
static constexpr InsetCrown insetCrowns[] = {
    {0x16779,0x7EF48,0x5DA38,0xC0C2E,0x79040,{19.34f,33.67f,19.21f,33.55f,16.654f}},
    {0x1677D,0x815C0,0x5DA33,0xC0C2F,0x7BAB9,{53.54f,46.91f,53.39f,46.84f,23.40f}},
    {0x16778,0x813CE,0x1ECFB,0xF3D0A,0x7BAB9,{53.4f,68.58f,53.27f,68.5f,34.23f}},
    {0x16778,0x813CD,0x1ECFB,0xF3D0A,0x7BAB9,{53.4f,68.58f,53.27f,68.5f,34.23f}},
    {0x16778,0x81401,0x1ECFB,0xF3D0A,0x7904D,{40.2f,70.7f,40.07f,70.54f,34.664f}},
    {0x16778,0x81405,0x1ECFB,0xF3D0A,0x7904D,{40.2f,70.7f,40.07f,70.54f,34.664f}}
};

// Replay the two affected placements using actual table panes. A street
// view also checks its interior reference before drawing the exterior.
static int checkPatchedWall(const LiveViews::Pane& pane, bool ussep, bool wsu)
{
    const bool hut=pane.ref==0xDDDFB;
    const bool turned=hut && ussep;
    RE::TESFile source{"Window Shadows Ultimate.esp"};
    RE::TESBoundObject original{hut?0x5AC23u:0x87801u, hut?
        "Architecture\\Farmhouse\\Interior\\FarmIntEnd03.nif":
        "Architecture\\WhiteRun\\WRInteriors\\WRCastle\\WRIntCastleWallStrWin01.nif"};
    RE::TESBoundObject patch{0x13C7E,"Architecture\\Farmhouse\\Interior\\FarmIntEnd01.nif"};
    RE::TESBoundObject swapped{0xE8000000u+(hut?(turned?0xF69u:0xF6Bu):0xFE4u),hut?
        (turned?"architecture\\farmhouse\\interior\\ws_farmintend01.nif":
                "architecture\\farmhouse\\interior\\ws_farmintend03.nif"):
        "architecture\\whiterun\\wrinteriors\\wrcastle\\ws_wrintcastlewallstrwin01.nif",&source};
    RE::TESObjectREFR room{hut?0xDB070u:0x04018F4Bu};
    RE::TESObjectREFR ref{hut?0xDDDFBu:0x0402C7C5u,wsu?&swapped:(turned?&patch:&original),&room};
    ref.pos=hut?RE::NiPoint3{529.474609f,513.023682f,60.901642f}:RE::NiPoint3{-510.f,340.f,-20.f};
    ref.angle.z=hut?(turned?3.88318467f:5.45398235f):3.14159274f;
    ref.scale=hut?1.f:.75f;
    RE::TESBoundObject::fixture=&original;
    RE::TESObjectREFR::fixture=&ref;
    CHECK(pane.base==original.id && pane.cell==room.id);
    float lift=-1.f;
    CHECK(originalPlaced(pane,nullptr,&lift));
    CHECK(lift==(wsu?.95f*ref.scale:0.f));
    ref.off=true;
    CHECK(!originalPlaced(pane));
    ref.off=false;
    ref.pos.x+=1.f;
    CHECK(!originalPlaced(pane));
    ref.pos.x-=1.f;
    ref.angle.z+=.01f;
    CHECK(!originalPlaced(pane));
    RE::TESBoundObject::fixture=nullptr;
    RE::TESObjectREFR::fixture=nullptr;
    return 0;
}
#endif

// Emit each side with the same interior key. Verify links before dereferencing.
int main(int argc, char** argv) {
#ifndef WINDOWS_NG_PREVIOUS
    {
        using namespace LiveViews;
        CHECK(matchingWallModel("shop/wall.nif","SHOP/WALL.NIF",false));
        CHECK(matchingWallModel("shop/wall.nif","lights\\shop\\WALL.nif",true));
        CHECK(!matchingWallModel("shop/wall.nif","lights/wall.nif",false));
        CHECK(!matchingWallModel("shop/wall.nif","shop/bare.nif",true));
        CHECK(!matchingWallModel("", "", true));
        struct Pair { ID ref, base; const char* name; };
        for (const auto& wall : {Pair{0x5D216,0x5D613,"wrintwallstr01wina.nif"},
                                Pair{0x5D215,0x5D614,"wrintwallcorwinl.nif"},
                                Pair{0x5D615,0x5D616,"wrintwallcorwinr.nif"},
                                Pair{0x5D20D,0x5D1D1,"wrintroofwall02.nif"},
                                Pair{0x87803,0xD06CD,"wrintcastlewallstrwin01double.nif"},
                                Pair{0x87807,0x87801,"wrintcastlewallstrwin01.nif"},
                                Pair{0x878C2,0x878C1,"wrintcastlewallbasestr01win.nif"}}) {
            const bool castle=wall.ref>=0x87800;
            const std::string folder=castle ? "architecture\\whiterun\\wrinteriors\\wrcastle\\" : "architecture\\whiterun\\wrinteriors\\";
            const std::string original=folder+wall.name, clone=folder+"WS_"+wall.name;
            RE::TESFile source{"Window Shadows Ultimate.esp"};
            RE::TESBoundObject vanilla{wall.base,original.c_str()};
            RE::TESBoundObject added{0xFE001827,clone.c_str(),&source};
            RE::TESObjectREFR cell{castle?0x165A3u:0x165B3u}, ref{wall.ref,&added,&cell};
            RE::TESObjectREFR::fixture=&ref;
            RE::TESBoundObject::fixture=&vanilla;
            Pane view{};
            view.cell=cell.id;
            view.ref=ref.id;
            view.base=wall.base;
            view.projected=castle || wall.base==0x5D1D1;
            CHECK(view.shopLight());
            view.referenceScale=1;
            CHECK(originalPlaced(view));
            float lift=0;
            CHECK(originalPlaced(view,nullptr,&lift) && lift==.95f);
            added.id=0xE8000DC7;
            CHECK(originalPlaced(view));
            source.name="Unrelated.esp";
            CHECK(!originalPlaced(view));
            source.name="Window Shadows Ultimate.esp";
            ref.pos.x=.51f;
            CHECK(!originalPlaced(view));
            ref.pos.x=0;
            ref.angle.z=.01f;
            CHECK(!originalPlaced(view));
            ref.angle.z=0;
            ref.scale=1.1f;
            CHECK(!originalPlaced(view));
            ref.scale=1;
            ref.off=true;
            CHECK(!originalPlaced(view));
            ref.off=false;
            added.mesh="architecture\\whiterun\\wrinteriors\\ws_wrintwallcorwinr.nif";
            CHECK(originalPlaced(view)==(wall.base==0x5D616));
            RE::TESObjectREFR::fixture=nullptr;
            RE::TESBoundObject::fixture=nullptr;
        }
        // A zero lift is a valid match. Check all depth bands and both DLCs.
        CHECK(shadowDepth(0x75C40)==0.f);
        CHECK(shadowDepth(0x3F8A2)==.95f);
        CHECK(shadowDepth(0x6B05B)==1.7f);
        CHECK(shadowDepth(0x7C94D)==3.75f);
        CHECK(shadowDepth(0x02009B7F)==.95f && shadowDepth(0x04026C7B)==.95f);
        CHECK(!shadowDepth(0x3507C94D));
        {
            RE::TESFile source{"WINDOW SHADOWS ULTIMATE.esp"};
            RE::TESBoundObject wall{0x7C94D,"architecture\\winterhold\\winterholdtowerintwall01.nif"};
            RE::TESBoundObject clone{0xFE001827,"Architecture\\Winterhold\\WS_WinterholdTowerIntWall01.nif",&source};
            RE::TESObjectREFR room{0x1380E}, ref{0xCA723,&clone,&room};
            RE::TESObjectREFR::fixture=&ref;
            RE::TESBoundObject::fixture=&wall;
            Pane view{};
            view.cell=room.id;
            view.ref=ref.id;
            view.base=wall.id;
            view.projected=true;
            view.referenceScale=ref.scale=.75f;
            float lift{};
            CHECK(originalPlaced(view,nullptr,&lift) && lift==3.75f*ref.scale);
            Pane roomPane{};
            view.inside=&roomPane;
            CHECK(!matchingWall(view,&clone,&lift));
            view.inside=nullptr;
            source.name="Window Shadows Ultimate.esp.bak";
            CHECK(!originalPlaced(view));
            source.name="Window Shadows Ultimate.esp";
            clone.mesh="other\\winterhold\\ws_winterholdtowerintwall01.nif";
            CHECK(!originalPlaced(view));
            RE::TESObjectREFR::fixture=nullptr;
            RE::TESBoundObject::fixture=nullptr;
        }
        // Only the surviving face of each Emperor's Tower wall is glass.
        for (ID ref : {0x73C5F,0x75BFC,0x73CC6}) {
            const bool solid=ref==0x73CC6;
            const std::string path="architecture\\solitude\\interiors\\";
            const auto original=path+(solid?"slgfwalsol01.nif":"slgftracon03.nif");
            const auto clone=path+(solid?"ws_slgfwalsol01_1.nif":"ws_slgftracon03_2.nif");
            Pane view{};
            view.cell=0x19454;
            view.ref=ref;
            view.base=solid?0x73C4E:0x75BC8;
            view.projected=true;
            view.normal.y=-1.f;
            view.center.y=151.15f;
            CHECK(shadowWall(view,original,clone)==(solid?.95f:1.7f));
            view.normal.y=1.f;
            CHECK(!shadowWall(view,original,clone));
            view.normal.y=-1.f;
            view.center.y+=1.f;
            CHECK(!shadowWall(view,original,clone));
            view.center.y-=1.f;
            view.ref=0x6630F;
            CHECK(!shadowWall(view,original,clone));
        }
        {
            // Lund's Hut may use either end cap, but only at the rotated placement.
            RE::TESFile source{"Window Shadows Ultimate.esp"};
            RE::TESBoundObject cap{0x13C7E,"architecture\\farmhouse\\interior\\farmintend01.nif"};
            RE::TESObjectREFR room{0xDB070}, ref{0xDDDFB,&cap,&room};
            RE::TESObjectREFR::fixture=&ref;
            Pane view{};
            view.cell=room.id;
            view.ref=ref.id;
            view.base=0x5AC23;
            view.referenceScale=1.f;
            view.referenceRotation.z=5.453981f;
            ref.angle.z=3.88318491f;
            float lift=-1.f;
            CHECK(originalPlaced(view,nullptr,&lift) && lift==0.f);
            cap.mesh="other\\farmintend01.nif";
            CHECK(!originalPlaced(view));
            cap.mesh="architecture\\farmhouse\\interior\\farmintend01.nif";
            RE::TESDataHandler::wsuLight=true;
            CHECK(originalPlaced(view,nullptr,&lift) && lift==0.f);
            cap.id=0xFE001827;
            cap.file=&source;
            cap.mesh="architecture\\farmhouse\\interior\\ws_farmintend01.nif";
            CHECK(originalPlaced(view,nullptr,&lift) && lift==.95f);
            ref.angle.z=view.referenceRotation.z;
            CHECK(!originalPlaced(view));
            RE::TESDataHandler::wsuLight=false;
            RE::TESObjectREFR::fixture=nullptr;
        }
        Pane p{};
        p.cell=0x165B3;
        CHECK(shopGlass(R"(textures\architecture\whiterun\WRWindows01.dds)","mesh:2"));
        CHECK(shopGlass("architecture/whiterun/wrwindows01.DDS",""));
        CHECK(shopGlass("","WRHouseStores01:7 - L1_WRHouseStores03:7 - L2_WRHouseStores01:7"));
        CHECK(!shopGlass("WRWindows01_n.dds","WRHouseStores01:6"));
        CHECK(!shopGlass("stone.dds","WRHouseStores01:70"));
        for (ID base:{0x5D610,0x5D613,0x5D614,0x5D616}) {
            p.base=base;
            CHECK(p.shopLight() && p.cutDepth(15.f)<1.f);
        }
        p.projected=true;
        CHECK(!p.shopLight());
        p.projected=false;
        p.cell=0x133C9;
        CHECK(!p.shopLight() && p.cutDepth(15.f)==15.f);
        p.cell=0x165B3;
        p.inside=&p;
        CHECK(!p.shopLight());
    }
    RE::TESDataHandler::wsuLoaded=argc>1 && std::string_view(argv[1])=="--wsu";
    unsigned palace=0;
#endif
#if __has_include("Portal/GlassArch.inl")
    std::array<unsigned, 2> arches{};
    unsigned tracery = 0, split = 0;
#ifndef WINDOWS_NG_PREVIOUS
    unsigned proudspire = 0, dormers = 0, mirrored = 0;
    std::set<RE::FormID> insetRefs;
#endif
#endif
    using namespace LiveViews;
    Bank bank;
#ifndef WINDOWS_NG_PREVIOUS
    if (argc>1 && std::string_view(argv[1])=="--arches") {
        CHECK(bank.rooms.size()==185 && bank.street.size()==175);
        const auto& inn=bank.rooms.at(0x13A7F);
        std::size_t panes=0;
        for (const auto& wall:inn) panes+=wall.panes.size();
        std::cerr << "Windpeak: " << panes << " panes, " << inn.size() << " views\n";
        CHECK(panes==76 && inn.size()==6);
        for (auto [cell,total]:{std::pair{0x165A3,26},std::pair{0x165B3,13},std::pair{0x165B6,13}}) {
            int count=0;
            for (const auto& wall:bank.rooms.at(cell)) for (const auto& fitted:wall.panes) {
                CHECK(fitted.shopLight());
                CHECK(fitted.cutDepth(15.f)<1.f);
                ++count;
            }
            CHECK(count==total);
        }
    }
    // Only surveyed player homes may use a locked exit to resolve the street.
    const std::set<RE::FormID> homes{0x165A8, 0x16778, 0x16A06, 0x16BDD,
                                     0x03002FEC, 0x03011CB3, 0x03016A56};
    CHECK(!playerHome(0));
    for (auto id : homes) CHECK(playerHome(id));
    for (const auto& [id, walls] : bank.rooms) CHECK(playerHome(id) == homes.contains(id));
#endif
    std::set<const Pane*> pointers;
    std::map<Exposure::Key, std::vector<const Pane*>> spans;
    std::set<Exposure::Key> keys;
    std::cout << std::setprecision(9);
    CHECK(bank.limit == 6);
    auto point = [](Point p) { std::cout << '\t' << p.x << '\t' << p.y << '\t' << p.z; };
    for (auto* data : {&bank.rooms, &bank.street}) {
        const bool outside = data == &bank.street;
        for (const auto& [cell, walls] : *data)
            for (const auto& group : walls) {
                CHECK(!group.panes.empty());
                for (const auto& p : group.panes) {
                    CHECK(p.valid() && cell == p.cell);
                    CHECK((p.inside != nullptr) == outside);
#if __has_include("Portal/GlassArch.inl")
                    auto quad = p.corners();
                    const float span = p.glassWidth(), height = p.glassHeight();
                    CHECK(span > 0.f && height > 0.f);
#ifndef WINDOWS_NG_PREVIOUS
                    if (p.arch.mirrorFoot) {
                        static constexpr FrameFit tips[] = {
                            {15.f,59.f,21.6f,92.2f,46.1f}, {12.9f,50.74f,18.576f,79.292f,39.646f},
                            {25.568f,108.884f,25.52f,108.84f,54.42f}};
                        CHECK(p.arch.lift==0.f);
                        CHECK(std::ranges::any_of(tips,[&](const auto& fit){ return fit.matches(p); }));
                        ++mirrored;
                    } else if (p.arch.lift < 0.f) {
                        CHECK(outside && p.style==Pane::Style::Clear && p.u0==0.f && p.u1==1.f);
                        const auto* fit=std::ranges::find(insetCrowns,p.ref,&InsetCrown::ref);
                        CHECK(fit!=std::end(insetCrowns) && insetRefs.insert(p.ref).second);
                        CHECK(fit->cell==p.cell && fit->shell==p.shell && fit->model==p.base);
                        CHECK(fit->roomModel==p.inside->base && fit->bounds.matches(p));
                    } else if (p.arch.lift==0.f) {
                        CHECK(span==p.width && height==p.height);
                        CHECK(p.arch.slope==0.f && p.arch.turn1==0.f && p.arch.turn2==0.f);
                    } else if (span<p.width || height<p.height) {
                        CHECK(std::ranges::any_of(insetFits,[&](const auto& fit){ return fit.matches(p); }));
                    }

                    if (p.rake != 0.f) {
                        ++palace;
                        CHECK(RE::TESDataHandler::wsuLoaded && !outside && p.projected);
                        CHECK(p.cell==0x1677C && p.base==0x93F06 && p.style==Pane::Style::Clear);
                        CHECK(p.ref>=0xE867A41B && p.ref<=0xE867A422 && p.arch.lift==0.f);
                        // The nine openings on the right are mirrored on the left.
                        // Heights are measured from each placed frame's origin.
                        static constexpr float corners[][4]={
                            {69.649f,82.014f,97.821f,110.186f}, {125.845f,139.126f,149.529f,162.810f},
                            {177.813f,191.570f,196.206f,209.963f}, {38.403f,54.268f,66.445f,82.310f},
                            {93.032f,109.812f,115.912f,132.692f}, {143.092f,160.347f,162.512f,179.767f},
                            {2.077f,21.320f,29.992f,49.235f}, {55.139f,75.296f,77.217f,97.374f},
                            {103.290f,123.921f,123.740f,144.370f}};
                        const auto d=p.center-p.referencePosition;
                        const bool left=d.x<0;
                        const unsigned col=std::abs(d.x)<30?0:std::abs(d.x)<55?1:2;
                        const unsigned row=d.z<corners[3*col+1][0]?0:d.z<corners[3*col+2][0]?1:2;
                        const auto lifted=p.corners(1.5f);
                        for (int i=0;i<4;++i) {
                            CHECK(std::abs(quad[i].x-p.center.x-(i%2?-6.35f:6.35f))<.002f);
                            CHECK(std::abs(quad[i].y-p.referencePosition.y-107.086f)<.002f);
                            CHECK(std::abs(quad[i].z-p.referencePosition.z-corners[3*col+row][i^int(left)])<.003f);
                            CHECK((lifted[i]-quad[i]+p.normal*1.5f).Length()<.001f);
                        }
                    } else
#endif
                    {
                        CHECK(std::abs((quad[1] - quad[0]).Length() - span) < .05f);
                        for (int i = 0; i < 2; ++i) {
                            CHECK(quad[i].z == p.center.z - height * .5f);
                            CHECK(quad[i + 2].z == p.center.z + (height * .5f + p.arch.lift));
                        }
                    }
                    if (p.arch.lift!=0.f
#ifndef WINDOWS_NG_PREVIOUS
                        || p.arch.mirrorFoot
#endif
                    ) {
                        if (p.arch.lift>0.f) ++arches[outside];
#ifndef WINDOWS_NG_PREVIOUS
                        if (outside && p.cell==0x16A06 && p.base==0x37F0F && p.inside->base==0x5D75E) {
                            CHECK((FrameFit{70.4f,111.19f,58.2f,94.8f,48.7f}.matches(p)));
                            ++dormers;
                        } else if (outside && p.cell == 0x16A06 && p.base == 0x37F0F) {
                            // The frame's painted edges sit beyond the surveyed rectangle.
                            CHECK(std::abs(span - 33.4f) < .1f);
                            CHECK(std::abs(height * .5f - 31.6f) < .1f);
                            CHECK(std::abs(height * .5f + p.arch.lift - 40.65f) < .1f);
                            ++proudspire;
                        }
#endif
                        CHECK(p.style != Pane::Style::Sash);
                        if (p.u0 != 0.f || p.u1 != 1.f) {
                            CHECK(outside && p.style == Pane::Style::Diamond);
                            ++split;
                        }
                        if (p.arch.gap > 0.f) {
                            CHECK(p.style == Pane::Style::Clear && p.arch.gap < p.arch.lift);
                            ++tracery;
                        }
                        float c[8];
                        p.arch.constants(c);
                        CHECK(c[0]==p.arch.lift);
#ifndef WINDOWS_NG_PREVIOUS
                        CHECK((c[7]==-3.f)==p.arch.mirrorFoot);
#endif
                        CHECK(c[4] == 0.f && c[5] > 0.f && c[5] < c[6] && c[6] < 1.f);
                        // Evaluate the shader's half outline from the peak to the jamb.
                        float previous = c[0];
                        for (int i = 0; i <= 64; ++i) {
                            float x = i / 64.f, rise = c[0];
                            for (int k = 0; k < 3; ++k)
                                rise += c[k + 1] * std::max(0.f, x - c[k + 4]);
                            CHECK(rise <= previous + .0001f && rise > -height * .5f);
                            previous = rise;
                        }
                    } else {
                        CHECK(p.arch.lift == 0.f);
                    }
#endif
                    if (outside)
                        CHECK(pointers.contains(p.inside));
                    const auto& a = outside ? *p.inside : p;
#ifndef WINDOWS_NG_PREVIOUS
                    if (a.ref==0xDDDFB || a.ref==0x0402C7C5) {
                        CHECK(checkPatchedWall(a,false,RE::TESDataHandler::wsuLoaded)==0);
                        CHECK(checkPatchedWall(a,true,RE::TESDataHandler::wsuLoaded)==0);
                    }
#endif
                    auto key = Exposure::key(a.cell, a.ref, a.center);
                    auto [id, ref, x, y, z] = key;
                    if (!outside) {
                        pointers.insert(&p);
                        CHECK(keys.insert(key).second);
                    } else {
                        CHECK(p.cell == a.cell && p.ref == a.ref && p.door == a.linked &&
                               p.linked == a.door);
                        CHECK(p.world && p.shell);
                        spans[key].push_back(&p);
                    }
                    std::cout << (outside ? 'E' : 'W') << '\t' << std::hex << id << '\t' << ref << std::dec
                              << '\t' << x << '\t' << y << '\t' << z << '\t';
                    std::cout << std::hex << p.door << '\t' << p.linked << '\t' << p.base << '\t' << p.world
                              << '\t' << p.shell << '\t' << p.cover.owner;
                    for (auto g : p.cover.blockers)
                        std::cout << '\t' << g;
                    std::cout << std::dec << '\t' << p.cover.rain << '\t' << p.cover.snow << '\t'
                              << p.cover.mapped << '\t' << p.u0 << '\t' << p.u1;
                    point(p.center);
                    point(p.normal);
                    point(p.outside);
                    point(p.outward);
                    point(p.referencePosition);
                    point(p.referenceRotation);
                    std::cout << '\t' << p.referenceScale << '\t' << p.width << '\t' << p.height << '\t'
                              << p.scale << '\t' << int(p.style) << '\t' << p.projected;
                    std::cout << '\t' << group.mapping.scale;
                    point(group.mapping.translate);
                    std::cout << '\t';
                    for (auto v : p.cover.shade.visible)
                        std::cout << "0123456789ABCDEF"[v];
                    std::cout << '\n';
                }
            }
    }
#if __has_include("Portal/GlassArch.inl")
    if (argc > 1 && std::string_view(argv[1]) == "--arches") {
        std::cerr << "Arched sections, interior and street: " << arches[0] << ", " << arches[1] << '\n';
        CHECK(arches[0] == 1212 && arches[1] == 1030);
        CHECK(tracery == 136 && split == 33);
#ifndef WINDOWS_NG_PREVIOUS
        CHECK(proudspire==5 && dormers==4 && mirrored==71);
        CHECK(insetRefs.size()==std::size(insetCrowns));
#endif
    }
#endif
#ifndef WINDOWS_NG_PREVIOUS
    CHECK(palace==(RE::TESDataHandler::wsuLoaded?144u:0u));
#endif
    std::map<RE::FormID,unsigned> towers;
    for (auto& [k, v] : spans) {
        std::ranges::sort(v,{},&Pane::u0);
        float prev = 0.f;
        for (auto p : v) {
            CHECK(p->u0>=0.f && p->u1>p->u0 && p->u1<=1.f);
            if (p->u0<prev) {
#if __has_include("Portal/WhiterunGlass.h")
                // Two physically separate tower windows can share one source pane.
                CHECK(v.size()==2 && p->u0==0.f && p->u1==1.f);
                const auto* other=v.front();
                CHECK(other!=p && other->u0==0.f && other->u1==1.f);
                for (const auto* pane:v)
                    CHECK(Portal::WhiterunGlass::CastleShell(pane->cell,pane->shell,pane->base));
                const auto delta=p->center-other->center;
                const Point along{-p->normal.y,p->normal.x,0.f};
                CHECK(Portal::WhiterunGlass::Separate(std::abs(delta.Dot(along)),std::abs(delta.z),
                      p->width+other->width,p->height+other->height));
                ++towers[p->cell];
#else
                CHECK(p->u0>=prev);
#endif
            }
            prev = p->u1;
        }
    }
#ifndef WINDOWS_NG_PREVIOUS
    if (argc>1 && std::string_view(argv[1])=="--arches")
        CHECK(towers.size()==2 && towers[0x165A3]==4 && towers[0x80C6A]==9);
#endif
}
#endif  // WINDOWS_NG_FIXTURE_ONLY
