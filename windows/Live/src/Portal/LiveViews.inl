// Living Windows NG. Included inside the portal renderer's private namespace.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "WindowForms.h"
namespace LiveViews {
using Point = RE::NiPoint3;
using ID = RE::FormID;
#include "PaneWeather.inl"
#include "GlassArch.inl"
// Surveyed player homes with a street view. Resolve the Hearthfire slot
// from the loaded masters, just as we do for the window tables.
inline bool playerHome(ID cell) {
    switch (cell) {
    case 0x165A8: // Breezehome
    case 0x16778: // Hjerim
    case 0x16A06: // Proudspire Manor
    case 0x16BDD: // Honeyside
        return true;
    }
    return cell && (cell==WindowForms::runtime(0x03002FEC) ||
                    cell==WindowForms::runtime(0x03011CB3) ||
                    cell==WindowForms::runtime(0x03016A56));
}
struct Pane {
    Exposure cover{};
    GlassWeather::Glass glass{};
    float previousBank{};
    float direct{},air{};
    // A street opening borrows the simulation on the room side. These
    // pointers are bound only after all interior vectors have been fitted.
    const Pane* inside{};
    bool projected{};
    ID world{},shell{};
    float u0{},u1{1.f};
    // Interior limits of the two mullions within a three-light transom.
    std::array<float,4> transom{};
    GlassWeather::Surface coating() const {
        const auto& p=inside ? *inside : *this;
        auto c=GlassWeather::coat(storm.history,p.glass,p.cover.rain,p.cover.snow);
        // Volkihar has no flat shelf. Skip both the projected snow bank
        // and its 3D ledge, leaving the frost and droplets on the glass.
        c.drift=arch.mirrorFoot ? 0.f :
            std::lerp(p.previousBank*p.cover.snow,c.drift,GlassWeather::unit(storm.pending*8.f));
        return c;
    }
    ID cell{}, door{}, linked{}, ref{}, base{};
    Point center{}, normal{}, outside{}, outward{};
    float width{}, height{}, scale{};
    enum class Style { Diamond, Sash, Clear } style{};
    // Match a room and its surveyed kit together. The street and any
    // unrelated room using the same glass must keep their original shapes.
    bool shopLight() const {
        if (inside || style!=Style::Diamond) return false;
        if (Portal::WhiterunGlass::Interior(cell,base)) return true;
        if (projected) {
            return (cell==0x165B3 || cell==0x165B6) && base==0x5D1D1;
        }
        if (cell==0x165B3 || cell==0x165B6) {
            if (base==0x5D613 || base==0x5D614 || base==0x5D616 || base==0x5D610) return true;
        }
        return (cell==0x165B6 || cell==0x1DB4E) &&
               (base==0x6175E || base==0x61761 || base==0x61762);
    }
    // At close range the main camera's near plane can fall between the
    // live sheet and the painted glass behind it. Keep positive depth only.
    bool nearGlass() const { return shopLight() || (inside && Portal::WhiterunGlass::Interior(cell,inside->base)); }
    float cutDepth(float nearPlane) const { return nearGlass() ? .01f : nearPlane; }
    bool gallerySill() const {
        // High Hrothgar uses a deep stone reveal. Only the paired panes
        // have a sill on the exterior tower model.
        return style==Style::Clear && cell==0x00087764u && !projected;
    }
    bool greatHall() const {
        return style==Style::Clear && cell==WindowForms::runtime(0x04018F4Bu);
    }
    Point referencePosition{}, referenceRotation{};
    float referenceScale{};
    bool valid() const {
        const auto good=[](const Point& p){return p.Length()<600000.f;};
        return cell && door && linked && ref && base && referenceScale>0 && referenceScale<32 && good(referencePosition) && good(referenceRotation) && good(center) && good(outside) &&
            std::abs(normal.Length()-1.f)<.01f && std::abs(outward.Length()-1.f)<.01f &&
            width>2 && width<1024 && height>2 && height<1024 && scale>.2f && scale<4.f;
    }
    GlassArch arch{};
    float rake{};
    // Windhelm's extra palace lights are parallelograms. Match the
    // individual opening before sloping its upper and lower edges.
    float palaceSlope() const {
        const auto local=ref&0xFFFFFFu;
        if (inside || !projected || cell!=0x1677C || base!=0x93F06 ||
            style!=Style::Clear || normal.y<.999f || local<0x67A41B || local>0x67A422) return 0.f;
        auto* data=RE::TESDataHandler::GetSingleton();
        if (!data || !data->GetLoadedModIndex("Window Shadows Ultimate.esp") ||
            data->LookupFormID(local,"Window Shadows Ultimate.esp")!=ref) return 0.f;
        struct Light { float dx,dz,slope; };
        static constexpr Light lights[]={
            {18.f,89.917f,.97363f}, {18.f,144.327f,1.04574f}, {18.f,193.888f,1.08323f},
            {44.4f,60.357f,1.24924f}, {44.4f,112.862f,1.32128f}, {44.4f,161.429f,1.35868f},
            {70.7f,25.656f,1.51518f}, {70.7f,76.256f,1.58716f}, {70.7f,123.830f,1.62448f}
        };
        const auto d=center-referencePosition;
        for (const auto& light:lights) {
            if (std::abs(std::abs(d.x)-light.dx)<.4f && std::abs(d.z-light.dz)<.4f)
                return d.x>0 ? light.slope : -light.slope;
        }
        return 0.f;
    }
    void fitArch(const WindowTables::Layers& layers) {
        rake=palaceSlope();
        if (style==Style::Sash) return;
        const ID model=layers.archBase(base);
        const ID room=inside ? layers.archBase(inside->base) : model;
        // Each Solitude grid has four rows. Only the four lights in the
        // top row reach the little arches under the stained glass.
        if (!inside && style==Style::Clear && model==0x6ABB2 &&
            std::abs(width-13.152f)<.05f && std::abs(height-14.836f)<.05f &&
            std::abs(center.z-referencePosition.z-103.333f)<.05f) {
            arch=GlassArch::tracery(height);
            return;
        }
        // Each end wall in Candlehearth has a stone divider between
        // quarter lights. The tall edge changes sides across the divider
        // and again when seen from the street.
        if (room==0x54AB3 && model==(inside ? 0x37E42u : room) && ref==0x54AB4 &&
            style==Style::Clear && u0==0.f && u1==1.f) {
            const auto& light=inside ? *inside : *this;
            if ((std::abs(light.height-174.f)<.05f || std::abs(light.height-103.f)<.05f) &&
                std::abs(light.normal.x)>.999f) {
                const bool peakRight=(light.center.y>-3695.f)==(light.normal.x<0.f);
                arch.gap=(inside ? !peakRight : peakRight) ? -5.f : -6.f;
                return;
            }
        }
        arch=archFor(model,room,ref,width,height,inside!=nullptr,
                    style==Style::Diamond,u0!=0.f || u1!=1.f);
    }
    float glassWidth() const {return arch.span>0.f ? arch.span : width;}
    // The short light above a gallery and the long pane beneath it may
    // look into the same room. Keep lead spacing in local glass units.
    bool ownLattice() const {
        if (!inside || u0!=0.f || u1!=1.f) return false;
        // Only one light anchors the view through a College street arch.
        // Scale the water, frost and sill to the entire outside opening.
        if (cell==0x16A0C && shell==0x3E710 && base==0x37F0C &&
            ((inside->base==0x6ABB2 && inside->width<14.f && width>85.f) ||
             (inside->base==0x6AD33 && inside->width<14.f && width>85.f) ||
             (inside->base==0x6D7CF && inside->width<15.f && width>48.f))) return true;
        return Portal::WhiterunGlass::CastleShell(cell,shell,base);
    }
    float glassHeight() const {return arch.fullHeight>0.f ? arch.fullHeight : height;}
    std::array<Point,4> corners(float lift=0.f) const {
        const Point side=Point{-normal.y,normal.x,rake}*(.5f*glassWidth());
        // The measured centre anchors both cameras. The arch adds height
        // only above the shoulder. The lower edge is the weathered sill.
        const Point bottom{0,0,.5f*glassHeight()}, top{0,0,.5f*glassHeight()+arch.lift};
        // Some shadow meshes have a second sheet in front of the original.
        // Leave the camera transform and the weather key on the surveyed plane.
        const auto c=center-normal*lift;
        return {c-side-bottom, c+side-bottom, c-side+top, c+side+top};
    }
};
struct Wall {
    Pane anchor{};
    std::vector<Pane> panes;
    RE::NiTransform mapping{};
    bool joined(const Pane& p) const {
        // An inside-only projection estimates the facade depth. Do not let
        // it pull the fitted camera away from a measured pair next to it.
        if (p.projected != anchor.projected) return false;
        // Adjacent panes can share a camera only when the two facades
        // place them at the same spacing. Work in room coordinates for
        // both directions and leave each leaded grid together.
        if (p.cell==anchor.cell && !p.projected) {
            const auto& room=p.inside ? *p.inside : p;
            const auto& first=anchor.inside ? *anchor.inside : anchor;
            if (room.cell==0xA6D8E && room.ref!=first.ref &&
                (room.ref==0xBDDB2 || room.ref==0xBDDB3) &&
                (first.ref==0xBDDB2 || first.ref==0xBDDB3)) return false;
            if (room.cell==0x16A07 && room.base==0x5D758 && first.base==room.base &&
                room.ref!=first.ref && room.normal.y>.999f && first.normal.y>.999f &&
                (room.ref==0x5D764 || room.ref==0x5D765) &&
                (first.ref==0x5D764 || first.ref==0x5D765)) return false;
            // These paired casements share a single wall reference. The
            // spacing is 111 units in the room and only 49 on the street.
            if (room.ref==first.ref && (room.base==0x6181B || room.base==0x3EE55) &&
                (room.cell==0x165B1 || room.cell==0x36ED5 || room.cell==0xDEBCD ||
                 room.cell==WindowForms::runtime(0x04018F47u) ||
                 room.cell==WindowForms::runtime(0x04018F4Au)) &&
                (room.center-first.center).Length()>40.f) return false;
            switch (room.cell) {
            case 0x1678B: case 0x16788: case 0x7D033: case 0x1678C:
            case 0x1677E: case 0x1677D: case 0x16779: {
                const auto arched=[](const Pane& light) {
                    return light.base==0x79036 || light.base==0x7903A ||
                        light.base==0x79040 || light.base==0x7904D || light.base==0x7BB5F;
                };
                if (room.ref!=first.ref && (arched(room) || arched(first))) return false;
                // Three separate rooflights above the White Phial. The
                // smithy has a mixture of paired and outward-only lights.
                if (room.ref==first.ref && (room.ref==0x7D1C0 || room.ref==0x7D137 ||
                    room.ref==0x7D139) && (room.center-first.center).Length()>5.f) return false;
                break;
            }
            default: break;
            }
        }
        // Both levels use the same end wall at Candlehearth. The upper pair
        // is recessed, so each level needs its own clipping plane.
        if (p.cell==0x16789 && p.ref==0x54AB4 && anchor.ref==p.ref &&
            (p.height>120.f)!=(anchor.height>120.f)) return false;
        // A straight wall inside can step sideways on the outer mesh.
        // Compare in room coordinates for both directions of the view.
        if (p.cell==anchor.cell && !p.projected && (p.cell==0x16789 || p.cell==0x16778)) {
            const Pane& room=p.inside ? *p.inside : p;
            const Pane& first=anchor.inside ? *anchor.inside : anchor;
            if (p.cell==0x16789 && room.ref==0x54AB4 && first.ref==room.ref &&
                room.base==0x54AB3 && first.base==room.base &&
                room.height<30.f && first.height<30.f) {
                // The last bank of four at Candlehearth is offset by
                // 128 units from the continuation of the other two.
                const Point across{-room.normal.y,room.normal.x,0.f};
                const Point street{-room.outward.y,room.outward.x,0.f};
                const float gap=(room.center-first.center).Dot(across);
                if (std::abs((room.outside-first.outside).Dot(street)-gap)>8.f) return false;
            }
            // Hjerim has different spacing between dormers and within
            // each triplet. Keep a single transform per window frame.
            if (p.cell==0x16778 && room.ref!=first.ref) {
                const auto triplet=[](const Pane& light) {
                    return light.base==0x79036 || light.base==0x7903A || light.base==0x79040;
                };
                if (triplet(room) || triplet(first)) return false;
            }
        }
        // Each pair of College grids is fitted to its own stone surround.
        if (p.cell==0x16A0C) {
            const auto& opening=p.inside ? *p.inside : p;
            const auto& first=anchor.inside ? *anchor.inside : anchor;
            if ((opening.base==0x6ABB2 || opening.base==0x6AD33 || opening.base==0x6D7CF ||
                 first.base==0x6ABB2 || first.base==0x6AD33 || first.base==0x6D7CF) &&
                p.ref!=anchor.ref) return false;
            // The stairs have two grids 288 units apart in a single wall.
            if (opening.base==0x6AD33 && std::abs(opening.center.x-first.center.x)>100.f)
                return false;
        }
        // The upper storey does not always have the same vertical scale as
        // the facade below. Split it when its height error would be visible.
        const auto& a=anchor.greatHall() && anchor.inside ? *anchor.inside : anchor;
        const auto& b=p.greatHall() && p.inside ? *p.inside : p;
        const auto nearSpan=b.center-a.center, farSpan=b.outside-a.outside;
        if (a.greatHall()) {
            // The entrance separates two banks of three windows. Spacing
            // within a bank fits the measured scale, the central gap does not.
            // Compare both directions in room coordinates so the two lights
            // above and below each rail share one camera on either side.
            const Point along{-a.normal.y,a.normal.x,0.f};
            const Point across{-a.outward.y,a.outward.x,0.f};
            if (std::abs(nearSpan.Dot(along)*a.scale-farSpan.Dot(across))>12.f) return false;
        }
        const float mismatch=farSpan.z-nearSpan.z*a.scale;
        const bool coplanar=p.shell==anchor.shell && std::abs(mismatch)<30.f && p.style==anchor.style && p.door==anchor.door && p.linked==anchor.linked && p.normal.Dot(anchor.normal)>.999f &&
            p.outward.Dot(anchor.outward)>.999f &&
            std::abs((p.center-anchor.center).Dot(p.normal))<18.f &&
            std::abs((p.outside-anchor.outside).Dot(p.outward))<24.f;
        // The narrow paired lights are much closer on these facades than in
        // their rooms. Check the projected error before sharing a street view.
        const bool narrowPair=p.inside && (p.cell==0x165B7 || p.cell==0x1DB4E) &&
            (p.arch.lancet || anchor.arch.lancet);
        // Two downstairs projections in Angeline's face the alley in the
        // opposite order on the two meshes. Check the full fit before
        // letting either projection move the camera of its neighbour.
        const bool apothecary=p.cell==0x16A11 && !p.inside && p.projected;
        // At Hjerim the outer pair spans three interior lights. Sharing
        // the street camera shifts each sightline into a timber upright.
        const bool hjerimDormer=p.inside && p.cell==0x16778 && p.shell==0x1ECFB &&
            (p.ref==0x81401 || p.ref==0x81405);
        // Some sashes at the Winking Skeever are a room apart inside
        // but side by side on the street. Only share the camera if all
        // the projected centers remain inside their respective frames.
        const bool skeever=p.cell==0x16A0E && (p.inside ? p.shell==0x493AB : p.door==0x16A8A);
        if (!coplanar || (!apothecary && !narrowPair && !hjerimDormer && !skeever &&
            !Portal::WhiterunGlass::Gallery(p.cell))) return coplanar;
        // Coplanar towers can share a single opening in the smaller room.
        // Check the complete prospective fit once at table load, never at
        // draw time. A new pane must not displace the views already fitted.
        if (p.inside && std::ranges::any_of(panes,[&](const Pane& q){return p.inside==q.inside;}))
            return false;
        Wall trial=*this;
        trial.panes.push_back(p);
        trial.fit();
        const Point across{-anchor.outward.y,anchor.outward.x,0.f};
        return std::ranges::all_of(trial.panes,[&](const Pane& q){
            const auto error=q.outside-trial.mapping*q.center;
            return std::abs(error.Dot(across))<=12.f;
        });
    }
    void fit() {
        const auto& n=anchor.normal;
        const auto& m=anchor.outward;
        const float c=n.Dot(m), s=n.x*m.y-n.y*m.x;
        mapping.rotate=RE::NiMatrix3({c,-s,0.f},{s,c,0.f},{0.f,0.f,1.f});
        // Fit horizontal spacing across the complete wall. Never refit on just
        // the currently visible panes, which would shift the street at the edge.
        Point inside{}, outside{};
        const float k=1.f/float(panes.size());
        for (const auto& p:panes) { inside+=p.center*k; outside+=p.outside*k; }
        const Point across{-n.y,n.x,0};
        const auto farAcross=mapping.rotate*across;
        float denom=0.f, numer=0.f;
        for (const auto& p:panes) {
            float u=(p.center-inside).Dot(across);
            denom+=u*u;
            numer+=u*(p.outside-outside).Dot(farAcross);
        }
        mapping.scale=denom>4096.f && numer>0 ? std::clamp(numer/denom,.50f,1.6f) : anchor.scale;
        mapping.translate=outside-(mapping.rotate*inside)*mapping.scale;
        anchor.center=inside;
        anchor.outside=outside;
    }
};
#include "StreetViews.inl"
// Whiterun shops have a single rectangular sheet on the inside and three
// pointed openings outside. Read the final street spans after table overrides
// so the room keeps its single camera, including for mirrored facades.
void fitTransoms(Rooms& rooms,const Rooms& street) {
    for (auto& [cell,groups]:rooms) {
        const auto it=street.find(cell);
        if (it==street.end()) continue;
        for (auto& group:groups) for (auto& room:group.panes) {
            const bool standard=std::abs(room.width-128.f)<.05f && std::abs(room.height-49.f)<.05f;
            const bool measured=std::abs(room.width-136.30166f)<.05f && std::abs(room.height-52.83679f)<.05f;
            if (room.projected || room.style!=Pane::Style::Diamond || (!standard && !measured)) continue;
            std::array<float,4> limits{};
            unsigned count=0;
            for (const auto& wall:it->second) for (const auto& light:wall.panes) {
                if (light.inside!=&room) continue;
                ++count;
                // The measured arch fit also checks the interior and exterior
                // models. An unpaired or replaced shop front stays continuous.
                if (light.arch.lift<=0.f || std::abs(light.height-28.2f)>.05f) continue;
                if (light.u0==0.f) limits[0]=light.u1;
                else if (light.u1==1.f) limits[3]=light.u0;
                else { limits[1]=light.u0; limits[2]=light.u1; }
            }
            if (count==3 && limits[0]>0.f && limits[0]<limits[1] &&
                limits[1]<limits[2] && limits[2]<limits[3] && limits[3]<1.f)
                room.transom=limits;
        }
    }
}
// Outdoor region containing each linked facade, grouped by the warm,
// cool and freezing areas used by Survival Mode. No Survival dependency.
inline float climate(ID cell) {
    // Frost-covered Solstheim settlements and the Sea of Ghosts.
    if (WindowForms::files().owns(4,cell) || WindowForms::files().owns(2,cell)) return -7.f;
    constexpr ID warm[]={
        0x133C6,0x133C7,0x133C8,0x133C9,0x133CA,0x1383A,0x13850,0x13856,
        0x13907,0x139E7,0x13A48,0x13A5C,0x13A71,0x13A72,0x13A73,0x13A76,
        0x13A78,0x13A79,0x13A8C,0x1522F,0x161EA,0x161EF,0x161F0,0x161F1,
        0x161F3,0x16BD3,0x16BD4,0x16BD9,0x16BDA,0x16BDB,0x16BDC,0x16BDD,
        0x16BDF,0x18BE0,0x1CB84,0x3A183,0x3A184,0x53081,0xEF325};
    constexpr ID freezing[]={
        0x1380E,0x1380F,0x13810,0x13812,0x13813,0x13814,0x13818,0x1382D,
        0x138CA,0x138CD,0x138CE,0x138CF,0x138D0,0x138E1,0x13A5D,0x13A7F,
        0x13A80,0x13A81,0x13A83,0x13A84,0x13A85,0x13A86,0x13A87,0x13A88,
        0x13A89,0x161FB,0x161FC,0x16205,0x16209,0x1620B,0x16774,0x16778,
        0x16779,0x1677C,0x1677D,0x1677E,0x1677F,0x16784,0x16785,0x16787,
        0x16788,0x16789,0x1678B,0x1678C,0x240B7,0x7D033,0x87764,0xC7348,
        0xCAB91,0xCAB92};
    static_assert(std::ranges::is_sorted(warm) && std::ranges::is_sorted(freezing));
    if(std::ranges::binary_search(warm,cell)) return 3.f;
    if(std::ranges::binary_search(freezing,cell)) return -7.f;
    return 0.f;
}
// Each surveyed gable has six paired panes and two narrower windows
// visible only from inside. Keep the whole row on the same camera.
// Do this after the fit and before binding any street pointers.
struct InnGable { ID cell, east, west; };
inline constexpr InnGable innGables[]{
    {0x13A7F,0xE06A6,0xE06A7}, // Windpeak Inn
    {0x138CE,0xE012C,0xE012D}, // Moorside Inn
    {0x13814,0xDDAD5,0xDDAD6}  // The Frozen Hearth
};
inline unsigned shareInnViews(std::vector<Wall>& list,const InnGable& inn) {
    unsigned saved=0;
    for (auto& extra:list) {
        const auto& a=extra.anchor;
        if (a.cell!=inn.cell || !a.projected || a.style!=Pane::Style::Sash ||
            (a.ref!=inn.east && a.ref!=inn.west) || std::abs(a.normal.x)<.999f ||
            extra.panes.size()!=2) continue;
        for (auto& wall:list) {
            const auto& b=wall.anchor;
            if (b.projected || b.ref!=a.ref || b.base!=a.base || b.door!=a.door ||
                b.linked!=a.linked || b.style!=a.style || wall.panes.size()!=6 ||
                a.normal.Dot(b.normal)<.999f || a.outward.Dot(b.outward)<.999f) continue;
            const bool fits=std::ranges::all_of(extra.panes,[&](const Pane& pane){
                return pane.ref==b.ref && pane.base==b.base && pane.projected &&
                       std::abs((pane.center-b.center).Dot(b.normal))<1.f &&
                       std::abs(pane.center.z-b.center.z)<2.f &&
                       (wall.mapping*pane.center-pane.outside).Length()<50.f;
            });
            if (!fits) continue;
            wall.panes.insert(wall.panes.end(),extra.panes.begin(),extra.panes.end());
            extra.panes.clear();
            ++saved;
            break;
        }
    }
    if (saved) std::erase_if(list,[](const Wall& wall){return wall.panes.empty();});
    return saved;
}

struct Bank {
    Rooms rooms,street;
    Bank(const Bank&)=delete;
    Bank& operator=(const Bank&)=delete;
    bool trace{};
    unsigned limit{4};
    unsigned generation{};
    float nextReport{};
    // Update nearby buildings together, before testing visibility. Looking
    // away from the windows or stepping outside must not pause the thaw.
    void update(ID cell,Point street,float dt) {
        if(!(dt>0)) return;
        const bool reset=generation!=storm.generation;
        generation=storm.generation;
        const bool report=trace && (reset || storm.history.seconds>=nextReport);
        if(report) nextReport=storm.history.seconds+2.f;
        for(auto& [id,groups]:rooms) {
            if(groups.empty()) continue;
            const auto& pos=groups.front().anchor.outside;
            const bool nearby=id==cell || (pos-street).SqrLength()<12288.f*12288.f;
            if(!nearby && !reset) continue;
            const float air=GlassWeather::airTemperature(storm.month,storm.hour,pos.y,pos.z,
                                                        storm.clarity,storm.target,climate(id));
            for(auto& group:groups) for(auto& p:group.panes) {
                if(reset) {p.glass={};p.previousBank=0.f;}
                if(!nearby) continue;
                p.air=air;
                const auto& n=p.outward;
                const auto& s=storm.sun;
                p.direct=storm.light*p.cover.shade.beam(n.Dot(s),n.x*s.y-n.y*s.x,s.z);
                p.previousBank=p.glass.bank;
                p.glass.advance(storm.target,air,p.direct,p.cover.rain,dt);
                if(report && cell==id) {
                    const auto coat=p.coating();
                    logger::info("LW thaw ref={:X} month={} hour={:.2f} weather={:X} air={:.2f} sun={:.3f} glass={:.2f} bank={:.3f} frost={:.3f} wet={:.3f}",
                        p.ref,storm.month,storm.hour,storm.weather,air,p.direct,p.glass.temperature,coat.drift,coat.frost,coat.water);
                }
            }
        }
    }
    Bank() {
        const auto root=Paths::PluginDirectory()/L"LivingWindowsNG";
        const auto ini=root/L"Live.ini";
        trace=GetPrivateProfileIntW(L"Windows",L"Trace",0,ini.c_str())!=0;
        limit=std::clamp(GetPrivateProfileIntW(L"Windows",L"MaxViews",4,ini.c_str()),1u,6u);
        const bool candidates=GetPrivateProfileIntW(L"Windows",L"Candidates",0,ini.c_str())!=0;
        const auto layers=WindowTables::load(root);
        const auto shelter=Exposure::load(layers);
        unsigned missing=0,unmapped=0,count=0,groups=0;
        std::map<Exposure::Key,size_t> positions;
        std::vector<Pane> selected;
        for(const auto& layer:layers) {
            WindowTables::Rows rows(layer,WindowTables::windows);
            while(rows.next()) {
                Pane p;
                std::string status, material;
                auto& row=rows.row;
                row>>std::hex>>p.cell>>p.door>>p.linked>>p.ref>>p.base>>std::dec
                   >>p.center.x>>p.center.y>>p.center.z>>p.normal.x>>p.normal.y>>p.width>>p.height
                   >>p.outside.x>>p.outside.y>>p.outside.z>>p.outward.x>>p.outward.y>>p.scale>>status>>material>>p.referencePosition.x>>p.referencePosition.y>>p.referencePosition.z
                   >>p.referenceRotation.x>>p.referenceRotation.y>>p.referenceRotation.z>>p.referenceScale;
                if (material=="sash") p.style=Pane::Style::Sash;
                else if (material=="clear") p.style=Pane::Style::Clear;
                else if (material!="diamond") continue;
                // A room can have more panes than the street model. Those views
                // look out only and never create an opening on a blank facade.
                if (!row || (status!="verified" && !(candidates && (status=="candidate" || status=="outward"))) || !p.valid()) continue;
                p.projected=status=="outward";
                const auto key=Exposure::key(p.cell,p.ref,p.center);
                if(!layers.includes(layer,key)) continue;
                auto [it,inserted]=positions.emplace(key,selected.size());
                if(inserted) selected.push_back(p);
                else selected[it->second]=p;
            }
        }
        for(auto& p:selected) {
            const auto hit=shelter.find(Exposure::key(p.cell,p.ref,p.center));
            if (hit!=shelter.end()) p.cover=hit->second;
            else ++missing;
            if (WindowForms::files().owns(3,p.cell) && !p.cover.owner) continue;
            if (!p.cover.mapped) ++unmapped;
            p.normal.Unitize(); p.outward.Unitize();
            p.fitArch(layers);
            auto& list=rooms[p.cell];
            auto match=std::ranges::find_if(list,[&](const Wall& w){ return w.joined(p); });
            if (match==list.end()) { list.emplace_back().anchor=p; match=std::prev(list.end()); ++groups; }
            match->panes.push_back(p);
            ++count;
        }
        for (auto& [_,list]:rooms) for (auto& w:list) w.fit();
        for (const auto& gable:innGables) {
            if (const auto inn=rooms.find(gable.cell); inn!=rooms.end()) groups-=shareInnViews(inn->second,gable);
        }
        loadStreet(layers,rooms,street);
        fitTransoms(rooms,street);
        if (unmapped) logger::warn("Living Windows: {} panes without sunlight data kept shaded",unmapped);
        if (missing) logger::warn("Living Windows: {} unmapped panes kept dry",missing);
        logger::info("Living Windows: {} panes, {} walls, {} cells, limit {}",count,groups,rooms.size(),limit);
    }
};
#ifndef WINDOWS_NG_PORTABLE
struct Job {
    Portal::Manager::WindowRoom room{};
    bool first{};
    const Wall* wall{};
    struct Sheet { const Pane* window; float lift; };
    std::vector<Sheet> visible;
    ScreenRect rect{1.f,0.f,1.f,0.f};
    float area{};
    int shadows{-1};   // the pair of shadow maps it reads (WindowShadows.h), -1: its own
    float behind{};    // how far behind it that pair's camera stands
};
#endif
// These pointers are private to the synchronous portal pass. A real doorway
// always uses the original transform and a null pane, even on an exception.
thread_local const Wall* wall=nullptr;
thread_local const Pane* pane=nullptr;
thread_local float paneLift=0.f;
// The three Whiterun shop wall meshes have a shallow diamond pane.
// Its outer edge is two units past the surveyed plane. The brazier rim
// starts eleven units past it, so leave a small clearance for the trim.
float wallInset(const Pane& p) {
    const auto& room=p.inside ? *p.inside : p;
    if (!room.projected && room.style==Pane::Style::Diamond &&
        (room.base==0x5D613u || room.base==0x5D614u || room.base==0x5D616u))
        return p.inside ? 6.f : 4.f;
    if (p.inside && room.cell==0x16A0C && room.base==0x6D7CF)
        return 45.f;
    if (p.inside) return 12.f;
    // Clear the second frame on the street side. The dormer logs
    // reach 63 units past the glass. Allow for the near plane
    // turning across a three-light opening when viewed off centre.
    // The shorter ground-floor framing needs a shallower cut.
    if (!p.projected && p.style==Pane::Style::Clear) {
        // Windhelm's street mullions are deeper on the projecting dormers.
        switch (p.ref) {
        case 0x7D304: case 0x7D305: case 0x7D306: case 0x7D307: return 75.f;
        case 0x79069: case 0x7BB3A: case 0x815FE:
        case 0xDA26A: case 0xDA26B: case 0xDA271: return 39.f;
        case 0x7BB17: case 0x7BB18: case 0x7BB1C: case 0x7BB2D: return 29.f;
        case 0x7904E: case 0x7904F: case 0x79057:
        case 0x79059: case 0x7905B: case 0x7D101: return 19.f;
        case 0x7D135: case 0x7D137: case 0x7D139: case 0x7D1C0: return 10.f;
        default: break;
        }
        if (p.cell==0x16778 && p.base==0x79036 && (p.ref==0x81402 ||
            p.ref==0x81406 || p.ref==0x8140A || p.ref==0x8140C)) return 75.f;
        if (p.cell==0x16778 && p.base==0x7903A &&
            (p.ref==0x81462 || p.ref==0x81466 || p.ref==0x8146A ||
             p.ref==0x8146C || p.ref==0x81470 || p.ref==0x81474)) return 39.f;
        // The College grids have their own leading. Keep the street's
        // stone mullions from showing through it a second time.
        if (p.cell==0x16A0C) {
            if (p.base==0x6D7CF) return 24.f;
            if (p.base==0x6AD33) return 21.f;
            if (p.base==0x6ABB2) {
                switch (p.ref) {
                case 0x6AD64: case 0x6AD66: case 0x6AD68: case 0x6AD89:
                case 0x6ADBD: case 0x6ADC7: case 0x6C904: return 32.f;
                default: return 21.f;
                }
            }
        }
    }
    // The palace's stone window trim stands 11 units proud of its glass.
    // Keep the viewing plane just outside that lip when facing the court.
    if (p.cell==0x16A04 && p.base==0x6D728 && p.style==Pane::Style::Clear &&
        (p.ref==0x6CD35 || p.ref==0x6CD36 || p.ref==0x6CE0C ||
         p.ref==0x6CDAA || p.ref==0x6D7FC || p.ref==0x6D804 || p.ref==0x6D806))
        return 13.f;
    // Gable beams at the two repaired inns project 16 units from the
    // glass. Clear the beam when the outer lights share the wall camera.
    if (!p.projected && p.style==Pane::Style::Sash && std::abs(p.normal.x)>.999f &&
        ((p.cell==0x138CE && (p.ref==0xE012C || p.ref==0xE012D)) ||
         (p.cell==0x13814 && (p.ref==0xDDAD5 || p.ref==0xDDAD6))))
        return 18.f;
    if (p.style==Pane::Style::Sash) return std::abs(p.normal.y)>.99f ? 28.f : 12.f;
    return p.style==Pane::Style::Clear ? 6.f : 21.f;
}
#ifndef WINDOWS_NG_PORTABLE
// Borrow the loaded cells only for this window pass.
struct Placement {
    RE::NiTransform transform;
    std::vector<RE::NiPointer<RE::NiAVObject>> roots;
};
thread_local const Placement* placement=nullptr;
#endif
thread_local float windowNear{};
thread_local bool coatOnly{};
thread_local const std::vector<RE::TESObjectCELL*>* actors=nullptr;
float glassSeed(const Pane& source) {
    return std::fmod(std::abs(source.center.x*.01339f+source.center.y*.03711f+
                           source.center.z*.0417f+float(source.ref%8191)*.2169f),37.f);
}
void fillWeather(float* c,const Point& eye) {
    if (!pane || !wall) return;
    const auto& h=storm.history;
    const auto& p=*pane;
    const auto coat=p.coating();
    const Point tangent{-p.normal.y,p.normal.x,0};
    const Point away=eye-p.center;
    const float scale=wall->mapping.scale;
    const auto& a=wall->anchor;
    const auto& source=p.inside ? *p.inside : p;
    const float seed=glassSeed(source);
    // The first two vectors affect the glass alone. The last three describe
    // precipitation on the street, shared by every section of this wall.
    // Illuminate both faces from the same outside exposure. The sill
    // sees diffuse sky under the eaves and direct sun through open rays.
    const float sky=std::sqrt(GlassWeather::unit(source.cover.snow));
    const float sillLight=.33f+.39f*sky+.12f*storm.clarity+.14f*source.direct;
    c[0]=coat.drops; c[1]=sillLight; c[2]=h.seconds; c[3]=seed;
    // The loft data is only used looking in. Looking out, pass the
    // measured reveal to the projected silhouette behind the glass.
    if(!p.inside && p.gallerySill()) {c[20]=3.f; c[21]=9.f;}
    // A negative Loft.w carries the final edge of the shop's right mullion.
    // The exterior uses its own measured outlines and the Great Hall uses +1.
    if(!p.inside && p.transom[3]>0.f) {
        c[20]=p.transom[0]; c[21]=p.transom[1];
        c[22]=p.transom[2]; c[23]=-p.transom[3];
    }
    // The covered face has no visible stone jamb to frame the glass.
    if (p.ref==0x74913 && !p.inside && p.cell==0x19454 && paneLift>=18.f) c[22]=2.f;
    c[4]=coat.water; c[5]=coat.drift; c[6]=coat.frost; c[7]=p.cover.rain;
    c[8]=away.Dot(tangent); c[9]=away.z; c[10]=-away.Dot(p.normal); c[11]=scale;
    c[12]=(p.center-a.center).Dot(tangent)*scale;
    c[13]=(p.center.z-a.center.z)*scale;
    c[14]=h.rain; c[15]=h.snow;
    c[16]=h.rainTime; c[17]=h.snowTime;
    c[18]=-p.outward.y*storm.windX+p.outward.x*storm.windY;
    c[19]=storm.daylight;
    if (p.inside) {
        // Negative scale marks a view into a room. Reuse the street
        // precipitation slots for the true limits of this piece of glass.
        c[11]=-scale;
        const auto& sheet=p.ownLattice() ? p : source;
        c[12]=p.u0; c[13]=p.u1; c[14]=sheet.glassWidth(); c[15]=sheet.glassHeight();
        // The west loft in the Great Hall extends through the plaster.
        // Pass the actual ray endpoints in room space to finish its exposed edge.
        if (!coatOnly && p.greatHall() && source.center.x < -416.f) {
            constexpr float floorZ=266.5f;
            const auto mapped=wall->mapping*p.center;
            c[20]=mapped.z-floorZ;
            c[21]=(wall->mapping*eye).z-floorZ;
            c[22]=mapped.x;
            c[23]=1.f;
        }
        // The palace's narrow stone bays look straight at the opposing
        // lit windows. Leave Loft.w free for transoms and floor cuts.
        if (!coatOnly && source.cell==0x16A04 && source.base==0x6D728 &&
            source.style==Pane::Style::Clear && p.shell==0x801E3)
            c[22]=1.f;
        // These short views look directly into a bright opposing pane.
        // Roll off its highlights without dimming the rest of the facade.
        if (!coatOnly && c[23]==0.f &&
            ((source.cell==0x16A09 && source.ref==0x5F019 && source.base==0x5B38A && p.base==0x37F0D) ||
             (source.cell==0x16A10 && source.ref==0xD5DA5 && source.base==0x57033 && p.base==0x37F08)))
            c[22]=3.f;
        // The west gallery and the high dormers face other lit windows.
        // Tone down the light coming through the room, before adding
        // the reflection on the outside of the pane.
        if (!coatOnly && c[23]==0.f && source.style==Pane::Style::Clear &&
            ((source.cell==0x16A0C && source.base==0x6ABE0 && p.shell==0x3E710) ||
             // The first guest room has a bright fill on the far shelf.
             (source.cell==0x16A0E && source.ref==0x608A0 && source.base==0x609CC && p.shell==0x493AB) ||
             (source.cell==0x16A06 && p.shell==0x37F10 &&
              ((source.base==0x5D75E && p.width>70.f) ||
               source.ref==0xE2CC3 || source.ref==0x5F07F))))
            c[22]=3.f;
        // The Frostmoth light shaft runs straight across the tower slit.
        if (!coatOnly && c[23]==0.f && source.base==0x9C8CE &&
            source.ref==WindowForms::runtime(0x0402ABA1) && p.base==WindowForms::runtime(0x0402AD44))
            c[22]=3.f;
        if(coatOnly) c[7]=-1.f;
    }
}
#ifndef WINDOWS_NG_PORTABLE
// The drift has its own depth and can project beyond the window. Reuse
// the active scene depth, jitter and state restoration of the glass draw.
void drawSill(ID3D11DeviceContext* context,ID3D11Buffer* buffer,const float* m,const float* origin) {
    if(!pane || !pane->inside || !buffer) return;
    const auto& p=*pane;
    // A pointed foot has no shelf. The three painted lights use the
    // per-light bank in the shader instead of one ledge through the frame.
    if (p.arch.lancet || p.arch.mirrorFoot || p.arch.paintedTrio) return;
    const float bank=p.coating().drift;
    if(!(bank>.018f)) return;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(context->Map(buffer,0,D3D11_MAP_WRITE_DISCARD,0,&mapped))) return;
    auto* dst=static_cast<float*>(mapped.pData);
    const auto& n=p.normal;
    const auto& sheet=p.ownLattice() ? p : *p.inside;
    const SillSnow::Opening opening{p.glassWidth(),p.glassHeight(),sheet.glassHeight(),p.u0,p.u1,
        glassSeed(*p.inside),bank,p.style==Pane::Style::Sash,p.style==Pane::Style::Diamond,
        p.inside->gallerySill() && p.base==0x0008118Cu,
        p.style==Pane::Style::Diamond && SillSnow::fullShackPane(p.cell,p.base,p.width,p.height)};
    const UINT count=SillSnow::build(opening,[&](const SillSnow::Vertex& v) {
        const float dx=-n.y*v.x-n.x*v.z,dy=n.x*v.x-n.y*v.z;
        for(int k=0;k<4;++k) *dst++=origin[k]+dx*m[k]+dy*m[4+k]+v.y*m[8+k];
        *dst++=v.along;
        *dst++=-1.f-v.curve; // negative Y distinguishes the bank from a portal texture
    });
    context->Unmap(buffer,0);
    const UINT stride=6*sizeof(float),offset=0;
    context->IASetVertexBuffers(0,1,&buffer,&stride,&offset);
    context->Draw(count,0);
}
struct Scope {
    ~Scope() {wall=nullptr; pane=nullptr; paneLift=0.f; windowNear=0.f; coatOnly=false;}
};

// A vertical section of paving seals just the west-facing view out of
// the Emperor's Tower. Keep the depth test and the original weather key.
// If an overhaul opens this alcove, use the existing recessed glass again.
float towerReveal(const Pane& p) {
    if (p.ref!=0x74913 || p.cell!=0x19454 || p.inside || !p.projected ||
        p.base!=0x73C4E || p.normal.x<.999f || p.style!=Pane::Style::Clear ||
        (p.center-Point{2280.85f,64.f,393.993f}).Length()>.05f) return 0.f;
    auto* slab=RE::TESForm::LookupByID<RE::TESObjectREFR>(0x10F6EF);
    if (!slab || slab->IsDisabled() || !slab->Get3D()) return 0.f;
    auto* cell=slab->GetParentCell();
    auto* base=slab->GetBaseObject();
    if (!cell || cell->GetFormID()!=p.cell || !base || base->GetFormID()!=0x73C47 ||
        (slab->GetPosition()-Point{2264.f,296.f,272.f}).Length()>.05f ||
        (slab->GetAngle()-Point{3.141593f,1.570796f,3.141593f}).Length()>.002f ||
        std::abs(slab->GetScale()-1.f)>.001f) return 0.f;
    return 18.f; // front face at X 2264, with 1.15 units of clearance
}
bool inFront(const Pane& p,const RE::NiCamera& cam,float reveal=0.f) {
    const auto& r=cam.world.rotate.entry;
    const auto& eye=cam.world.translate;
    const auto& f=cam.GetRuntimeData2().viewFrustum;
    const auto d=p.center-eye;
    const float side=d.Dot(p.normal)-reveal;
    if (side<(p.nearGlass() ? .01f : 3.f) || d.Length()>2600.f) return false;
    // Test the four actual corners against the frustum. A single vertex
    // behind the viewer must not turn an entirely hidden window into a full pass.
    unsigned outside=31;
    for(const auto& point:p.corners(reveal)) {
        auto delta=point-eye;
        const auto axis=[&](int i){return r[0][i]*delta.x+r[1][i]*delta.y+r[2][i]*delta.z;};
        const float z=axis(0), x=axis(2), y=axis(1);
        outside &= (z<p.cutDepth(f.fNear)?1:0)|(x<z*f.fLeft?2:0)|(x>z*f.fRight?4:0)|
                   (y<z*f.fBottom?8:0)|(y>z*f.fTop?16:0);
    }
    return !outside;
}
#endif
// Distances from the surveyed plane toward the room. All three WSU
// brightness options share the same geometry. Only measured source statics
// qualify, and a match also requires the owning file and the original path.
std::optional<float> shadowDepth(ID base) {
    switch(base) {
    case 0x13C7E: case 0x3EE46: case 0x3EE48: case 0x3EE4D: case 0x3EE55: case 0x3F8A2:
    case 0x3F8A4: case 0x3F8A5: case 0x3F8AB: case 0x3F8AD: case 0x539E5: case 0x539F5:
    case 0x57033: case 0x57227: case 0x5AC22: case 0x5AC23: case 0x5ACF3: case 0x5ACF4:
    case 0x5B382: case 0x5B38A: case 0x5B395: case 0x5D1D1: case 0x5D610: case 0x5D613:
    case 0x5D614: case 0x5D616: case 0x5D6A6: case 0x5D749: case 0x5D757: case 0x5D758:
    case 0x5D75D: case 0x5D75E: case 0x5D797: case 0x5ED80: case 0x5ED82: case 0x5ED83:
    case 0x609CC: case 0x6175E: case 0x61761: case 0x61762: case 0x6181B: case 0x63E2F:
    case 0x63E40: case 0x64B07: case 0x6ABB2: case 0x6D724: case 0x6D728: case 0x6E8F7:
    case 0x73B89: case 0x73B8A: case 0x73BFF: case 0x73C53: case 0x74A8D: case 0x74AAF: case 0x74AB0:
    case 0x75A9B: case 0x75AE9: case 0x77C05: case 0x79036: case 0x7903A: case 0x79040:
    case 0x7904D: case 0x7BAB9: case 0x7BB5F: case 0x7BB66: case 0x7DDB2: case 0x7EFBD:
    case 0x7F368: case 0x87801: case 0x878C1: case 0x93BB7: case 0x93EDF: case 0x93EF5: case 0x94EA9:
    case 0x96F9E: case 0x96FAF: case 0x98F25: case 0x98F26: case 0x98F2E: case 0x98F2F:
    case 0x98F51: case 0x98F52: case 0xA8949: case 0xA894A: case 0xCB915: case 0xD06CD:
    case 0xDFC12: case 0xDFC13: case 0xECCE1: case 0xF4767: case 0xF4768: case 0xF4769:
    case 0xF476A: case 0xF476B:
        return .95f;
    // The shadow meshes for the temple lanterns sit behind our glass.
    case 0x73C17: case 0x73C1A: case 0x73C40:
    case 0x54AB3: case 0x73C4E: case 0x73C50: case 0x75BC8: case 0x75C40: case 0x9A9CE:
    case 0x9A9D9: case 0x9A9E1: case 0x9AA0D: case 0x9AA0F: case 0x9DAF3: case 0xA28FE:
    case 0xA561C: case 0xA561D: case 0xA85E8: case 0xA85E9:
        return 0.f;
    case 0x6B05B: case 0x775A3: case 0x77606: case 0x7767A: case 0x7767B: case 0x77EE9:
    case 0x8316B: case 0x83171:
        return 1.70f;
    case 0x775AF: case 0x7C94D: case 0x10967E:
        return 3.75f;
    default:
        if (base && (base==WindowForms::runtime(0x02009B7Fu) ||
                     base==WindowForms::runtime(0x04026C7Bu))) return .95f;
        return {};
    }
}
bool pathEqual(std::string_view a,std::string_view b) {
    return a.size()==b.size() && (a.empty() || !_strnicmp(a.data(),b.data(),a.size()));
}
// The painted exterior is a single shape spanning several panes. At an
// angle its far end survives a camera-aligned near plane. Match only the
// window material, even if a mesh replacer splits or renames the shape.
bool shopGlass(std::string_view texture, std::string_view shape) {
    const auto slash=texture.find_last_of("/\\");
    if (slash!=std::string_view::npos) texture.remove_prefix(slash+1);
    return pathEqual(texture,"wrwindows01.dds") ||
        pathEqual(shape,"WRHouseStores01:7 - L1_WRHouseStores03:7 - L2_WRHouseStores01:7");
}
bool shadowOwner(RE::TESBoundObject* base) {
    const auto* file=base->GetFile(0);
    return file && pathEqual(file->GetFilename(),"Window Shadows Ultimate.esp");
}
std::optional<float> shadowWall(const Pane& p,std::string_view expected,std::string_view actual) {
    const auto depth=shadowDepth(p.base);
    if (!depth || expected.empty()) return {};
    const auto split=expected.rfind('\\');
    if (split==std::string_view::npos || split+1>=expected.size() ||
        !pathEqual(expected.substr(0,split+1),actual.substr(0,split+1)) ||
        actual.size()<split+4 || !pathEqual(actual.substr(split+1,3),"ws_")) return {};
    const auto leaf=actual.substr(split+4);
    if (pathEqual(expected.substr(split+1),leaf)) return depth;
    // The Emperor's Tower has three one-sided walls. The back of each
    // was sealed. Never draw the missing face through the masonry.
    if (p.cell==0x19454 && p.projected && p.normal.y<-.999f &&
        std::abs(p.center.y-p.referencePosition.y-151.15f)<.05f) {
        if ((p.ref==0x73C5F || p.ref==0x75BFC) && p.base==0x75BC8 &&
            pathEqual(leaf,"slgftracon03_2.nif")) return 1.7f;
        if (p.ref==0x73CC6 && p.base==0x73C4E &&
            pathEqual(leaf,"slgfwalsol01_1.nif")) return .95f;
    }
    return {};
}
// USSEP and WSU can each rotate the replacement end cap at Lund's Hut.
// The 24 window vertices still coincide to within .001 world units.
bool lundWall(const Pane& p,RE::TESBoundObject* actual) {
    if (p.inside || p.cell!=0xDB070 || p.ref!=0xDDDFB || p.base!=0x5AC23 ||
        std::abs(p.referenceRotation.z-5.453981f)>.001f || !actual->Is(RE::FormType::Static)) return false;
    auto* model=actual->As<RE::TESObjectSTAT>();
    if (!model || !model->GetModel()) return false;
    if (actual->GetFormID()==0x13C7E) {
        // USSEP alone uses the original Skyrim static with no second glass sheet.
        return pathEqual(model->GetModel(),"architecture\\farmhouse\\interior\\farmintend01.nif");
    }
    return shadowOwner(actual) && pathEqual(model->GetModel(),"architecture\\farmhouse\\interior\\ws_farmintend01.nif");
}
// A lighting plugin can clone a wall static to change its material.
// Accept only the same model, or the same mesh name in another directory
// with the same local bounds. Never accept a different facade by size.
bool matchingWallModel(std::string_view expected,std::string_view actual,bool sameBounds) {
    if (expected.empty() || actual.empty()) return false;
    const auto equal=[](std::string_view a,std::string_view b) {
        return a.size()==b.size() && !_strnicmp(a.data(),b.data(),a.size());
    };
    if (equal(expected,actual)) return true;
    const auto leaf=[](std::string_view s){return s.substr(s.find_last_of("/\\")+1);};
    return sameBounds && !leaf(expected).empty() && equal(leaf(expected),leaf(actual));
}
bool matchingWall(const Pane& p,RE::TESBoundObject* actual,float* lift) {
    if (p.inside || !actual || !actual->Is(RE::FormType::Static)) return false;
    const bool wsu=shadowOwner(actual);
    if (!wsu && !p.shopLight()) return false;
    auto* expected=RE::TESForm::LookupByID<RE::TESObjectSTAT>(p.base);
    auto* model=actual->As<RE::TESObjectSTAT>();
    if (!expected || !model || !expected->GetModel() || !model->GetModel()) return false;
    if (wsu) {
        if (const auto depth=shadowWall(p,expected->GetModel(),model->GetModel())) {
            if (lift) *lift=*depth*p.referenceScale;
            return true;
        }
    }
    if (!p.shopLight()) return false;
    const auto equal=[](const auto& a,const auto& b){return a.x==b.x && a.y==b.y && a.z==b.z;};
    const auto& a=expected->boundData;
    const auto& b=model->boundData;
    return matchingWallModel(expected->GetModel(),model->GetModel(),
        equal(a.boundMin,b.boundMin) && equal(a.boundMax,b.boundMax));
}
struct PlacementFailure {
    const char* reason{};
    ID expected{},actual{};
    float delta{};
};
bool originalPlaced(const Pane& p,PlacementFailure* failure=nullptr,float* lift=nullptr) {
    if (lift) *lift=0.f;
    const auto reject=[&](const char* reason,ID expected=0,ID actual=0,float delta=0.f) {
        if (failure) *failure={reason,expected,actual,delta};
        return false;
    };
    if (p.cover.owner) {
        // A built wing can turn a valid window into an internal wall. Both
        // sides of the glass follow the live enable state, including reloads.
        const auto* owner=RE::TESForm::LookupByID<RE::TESObjectREFR>(p.cover.owner);
        if (!owner || owner->IsDisabled()) return reject("owner_off",p.cover.owner);
        for (auto id:p.cover.blockers) if (id) {
            const auto* wing=RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
            if (wing && !wing->IsDisabled()) return reject("wing_on",0,id);
        }
    }
    const auto id=p.inside ? p.shell : p.ref;
    auto* ref=RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
    if (!ref) return reject("missing_ref",id);
    auto* base=ref->GetBaseObject();
    const bool quarterTurn=base && lundWall(p,base);
    if (!base || (base->GetFormID()!=p.base && !quarterTurn && !matchingWall(p,base,lift))) {
#ifndef WINDOWS_NG_PORTABLE
        if (failure && base && p.shopLight()) {
            auto* file=base->GetFile(0);
            auto* stat=base->As<RE::TESObjectSTAT>();
            logger::info("LW replacement ref={:X} plugin={} model={}",p.ref,
                file ? file->GetFilename() : std::string_view{},
                stat && stat->GetModel() ? stat->GetModel() : "");
        }
#endif
        return reject("base",p.base,base ? base->GetFormID() : 0);
    }
    auto* parent=ref->GetParentCell();
    if (!parent) return reject("no_parent");
    if (p.inside) {
        auto* world=ref->GetWorldspace();
        if (!world || world->GetFormID()!=p.world) return reject("world",p.world,world ? world->GetFormID() : 0);
    } else if (parent->GetFormID()!=p.cell) return reject("cell",p.cell,parent->GetFormID());
    if (ref->IsDisabled()) return reject("disabled");
    if (!ref->Get3D()) return reject("no_3d");
    const float position=(ref->GetPosition()-p.referencePosition).Length();
    if (!(position<.5f)) return reject("position",0,0,position);
    auto angle=p.referenceRotation;
    if (lift && p.rake!=0.f) *lift=1.5f*p.referenceScale;
    if (quarterTurn) {
        angle.z=3.88318467f;
        if (lift && base->GetFormID()!=0x13C7E) *lift=.95f*p.referenceScale;
    }
    const float rotation=(ref->GetAngle()-angle).Length();
    if (!(rotation<.002f)) return reject("rotation",0,0,rotation);
    const float scale=std::abs(ref->GetScale()-p.referenceScale);
    if (!(scale<.002f)) return reject("scale",0,0,scale);
    return true;
}
}
