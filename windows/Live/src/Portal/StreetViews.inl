// SPDX-License-Identifier: GPL-3.0-or-later
// Included after Wall in LiveViews.inl. All geometry here is expressed
// from the street. The linked surface on the far side is inside the room.
using Rooms=std::unordered_map<ID,std::vector<Wall>>;
void loadStreet(const WindowTables::Layers& layers,const Rooms& rooms,Rooms& street) {
    std::map<Exposure::Key,const Pane*> originals;
    for(const auto& [id,groups]:rooms) for(const auto& group:groups)
        for(const auto& p:group.panes)
            originals.emplace(Exposure::key(id,p.ref,p.center),&p);

    // Preserve survey order, including the disjoint spans of split panes.
    // Only a valid replacement can supersede the previous layer.
    std::vector<Pane> selected;
    std::map<const Pane*,std::vector<size_t>> spans;
    for(const auto& layer:layers) {
        const auto begin=selected.size();
        WindowTables::Rows rows(layer,WindowTables::exterior);
        while(rows.next()) {
            auto& row=rows.row;
            Point key{},face{};
            float bias{};
            Pane p;
            std::string material,status;
            if (!(row>>std::hex>>p.cell>>p.ref>>std::dec>>key.x>>key.y>>key.z>>
                  std::hex>>p.world>>p.shell>>p.base>>std::dec>>
                  p.center.x>>p.center.y>>p.center.z>>face.x>>face.y>>p.width>>p.height>>bias>>
                  material>>status>>p.referencePosition.x>>p.referencePosition.y>>p.referencePosition.z>>
                  p.referenceRotation.x>>p.referenceRotation.y>>p.referenceRotation.z>>p.referenceScale>>
                  p.u0>>p.u1)) continue;
            if(status!="candidate" || !p.world || !p.shell || !(key.Length()<600000.f) ||
               !(bias>=0.f && bias<=6.f && p.u0>=0.f && p.u1<=1.f && p.u1>p.u0)) continue;
            const auto id=Exposure::key(p.cell,p.ref,key);
            if(!layers.includes(layer,id)) continue;
            const auto it=originals.find(id);
            if(it==originals.end() || it->second->projected) continue;
            const auto& room=*it->second;
            if(!(face.Dot(room.outward)>.95f && std::abs(face.Length()-1.f)<.01f)) continue;
            face.Unitize();
            p.inside=&room;
            p.cover=room.cover;
            p.style=room.style;
            p.door=room.linked;
            p.linked=room.door;
            p.normal=face*-1.f;
            p.center+=face*bias;
            p.outward=room.normal*-1.f;
            const Point across{-room.normal.y,room.normal.x,0.f};
            const float offset=((p.u0+p.u1)*.5f-.5f)*room.width;
            p.outside=room.center+across*offset;
            // Keep the spacing of a grid in Black-Briar Lodge. The
            // individual metal borders differ in thickness on each side.
            const bool lodgeGrid=room.cell==0xA6D8E &&
                (room.ref==0xBDDB2 || room.ref==0xBDDB3);
            p.scale=room.greatHall() || lodgeGrid ? 1.f/room.scale :
                std::clamp((p.u1-p.u0)*room.width/p.width,.5f,2.25f);
            // At the College, a single street arch covers a grid of sixteen
            // small lights. Undo the anchor light's offset from the middle
            // of the arch so the whole grid shares one view into the room.
            if (p.cell==0x16A0C && p.base==0x37F0C && p.u0==0.f && p.u1==1.f &&
                (((room.base==0x6ABB2 || room.base==0x6AD33) && room.width<14.f && p.width>85.f) ||
                 (room.base==0x6D7CF && room.width<15.f && p.width>48.f))) {
                const auto delta=(p.center-face*bias)-room.outside;
                const Point along{-face.y,face.x,0.f};
                p.scale=1.f/room.scale;
                p.outside=room.center+(across*delta.Dot(along)+Point{0.f,0.f,delta.z})*p.scale;
            }
            if(!p.valid()) continue;
            p.fitArch(layers);
            auto& parts=spans[p.inside];
            if(!parts.empty() && parts.front()<begin) {
                for(auto i:parts) selected[i].inside=nullptr;
                parts.clear();
            }
            if(std::ranges::any_of(parts,[&](size_t i){
                const auto& other=selected[i];
                if(p.u0==0.f && p.u1==1.f && other.u0==0.f && other.u1==1.f &&
                   Portal::WhiterunGlass::CastleShell(p.cell,p.shell,p.base) &&
                   Portal::WhiterunGlass::CastleShell(other.cell,other.shell,other.base)) {
                    const auto delta=p.center-other.center;
                    const Point along{-p.normal.y,p.normal.x,0.f};
                    if (Portal::WhiterunGlass::Separate(std::abs(delta.Dot(along)),std::abs(delta.z),
                        p.width+other.width,p.height+other.height)) return false;
                }
                return p.u0<other.u1 && other.u0<p.u1;
            })) continue;
            parts.push_back(selected.size());
            selected.push_back(p);
        }
    }
    unsigned count=0;
    for(const auto& p:selected) {
        if(!p.inside) continue;
        auto& groups=street[p.cell];
        auto match=std::ranges::find_if(groups,[&](const Wall& w){return w.joined(p);});
        if(match==groups.end()) { groups.emplace_back().anchor=p; match=std::prev(groups.end()); }
        match->panes.push_back(p);
        ++count;
    }
    for(auto& [_,groups]:street) for(auto& group:groups) group.fit();
    logger::info("Living Windows: {} street openings into {} interiors",count,street.size());
}
