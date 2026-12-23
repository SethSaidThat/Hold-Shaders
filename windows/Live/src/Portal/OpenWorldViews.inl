// SPDX-License-Identifier: GPL-3.0-or-later
// Both the separate and merged spaces belong to Open World. Never load a cell, alter an attachment,
// or keep a reference to an Open World object outside this render pass.
#include "DoorDriveApi.h"
namespace OpenWorldViews
{
    using Cell = RE::TESObjectCELL;
    using Scene = RE::ShadowSceneNode;
    using Clock = std::chrono::steady_clock;
    using Facade = Portal::Render::Facade;
    using Room = Portal::Manager::WindowRoom;

    struct Attachment {
        RE::FormID destination{};
        std::uintptr_t scene{}, root{};
        bool merged{};
        bool operator==(const Attachment&) const = default;
    };
    struct Lifetime {
        Attachment key;
        std::uint32_t generation{};
        Clock::time_point quiet{};
        unsigned observations{};
        bool ready{}, checked{};
        Clock::time_point inspectAfter{};
    };
    constexpr auto capacity = Portal::Manager::kMaxShownRooms;
    std::array<Lifetime,capacity> tracked{};
    std::uint32_t sequence{};
    bool Owns(std::uint32_t generation)
    {
        return generation!=0 && std::ranges::any_of(tracked,[&](const auto& entry) {
            return entry.generation==generation;
        });
    }
    void Reset()
    {
        tracked={};
    }

    // Only the owner knows whether the primary space is ready. Unshown rooms
    // have no public readiness flag, so follow the owner's cold-load interval.
    SeamlessDoorInfo Primary()
    {
        static const auto query=[]() -> SeamlessPortal_DoorInfo_t {
            auto* host=::GetModuleHandleW(L"SeamlessSkyrim.dll");
            return host ? reinterpret_cast<SeamlessPortal_DoorInfo_t>(
                ::GetProcAddress(host,"SeamlessPortal_DoorInfo")) : nullptr;
        }();
        SeamlessDoorInfo info{};
        info.version=kSeamlessDoorInfoVersion;
        if (query && query(&info) && !info.gate) return info;
        return {};
    }

    // A persistent reference's parent can be the holding cell rather than
    // the actual street. Read only existing grid entries at the mapped pane.
    Cell* GridCell(RE::TESWorldSpace* world,int x,int y)
    {
        if (x<INT16_MIN || x>INT16_MAX || y<INT16_MIN || y>INT16_MAX) return nullptr;
        const auto it=world->cellMap.find(RE::CellID(static_cast<std::int16_t>(y),static_cast<std::int16_t>(x)));
        return it==world->cellMap.end() ? nullptr : it->second;
    }
    Cell* Street(const Facade& f)
    {
        auto* world=RE::TESForm::LookupByID<RE::TESWorldSpace>(f.world);
        if (!world) return nullptr;
        const auto valid=[&](Cell* c) {
            return c && c->IsAttached() && c->IsExteriorCell() && c->GetCoordinates() &&
                   c->GetRuntimeData().worldSpace==world;
        };
        auto* ref=RE::TESForm::LookupByID<RE::TESObjectREFR>(f.outside);
        auto* owner=ref ? ref->GetParentCell() : nullptr;
        if (valid(owner)) return owner;
        const auto x=std::floor(f.point.x/4096.f), y=std::floor(f.point.y/4096.f);
        if (!(x>=INT16_MIN && x<=INT16_MAX && y>=INT16_MIN && y<=INT16_MAX)) return nullptr;
        auto* pane=GridCell(world,static_cast<int>(x),static_cast<int>(y));
        return valid(pane) ? pane : nullptr;
    }

    bool Attached(Cell* cell)
    {
        return cell && cell->cellState.get()==Cell::CellState::kAttached && cell->IsAttached();
    }
    RE::NiNode* Root(Cell* cell)
    {
        const auto* data=Attached(cell) ? cell->GetRuntimeData().loadedData : nullptr;
        return data ? data->cell3D.get() : nullptr;
    }
    bool Quiet(Cell* cell)
    {
        const auto* data=cell->GetRuntimeData().loadedData;
        return data && !data->queuedRefCount && !data->criticalQueuedRefCount;
    }
    bool PrivateScene(Scene* scene)
    {
        return scene && scene->name=="SeamlessPortalScene" &&
               scene->GetRuntimeData().sceneGraphIndex==Portal::LightScene::kSlot;
    }
    Scene* Registered()
    {
        return RE::BSShaderManager::State::GetSingleton().shadowSceneNode[Portal::LightScene::kSlot];
    }

    Scene* MergedScene() {
        using Query=Scene* (*)(int);
        static const auto query=[]() -> Query {
            auto host=::GetModuleHandleW(L"SeamlessSkyrim.dll");
            return host ? reinterpret_cast<Query>(::GetProcAddress(host,"SeamlessPortal_MergedRoomScene")) : nullptr;
        }();
        return query ? query(0) : nullptr;
    }
    bool SameSpace(const RE::NiTransform& a,const RE::NiTransform& b)
    {
        if (!((a.translate-b.translate).SqrLength()<.5f && std::abs(a.scale-b.scale)<.0001f)) return false;
        for (int i=0;i<3;++i) for (int j=0;j<3;++j)
            if (!(std::abs(a.rotate.entry[i][j]-b.rotate.entry[i][j])<.0001f)) return false;
        return true;
    }
    bool GuestParent(RE::NiNode* parent,Cell* here) {
        auto* local=Root(here);
        if (!local || !parent) return false;
        if (parent==local->parent) return true;
        if (!here->IsInteriorCell()) return false;
        for (auto* p=parent; p; p=p->parent) if (p==local) return true;
        return false;
    }

    // Only the active interior can be clipped to the host doorway. Remember
    // what was visible before that cull, without taking ownership of the cell.
    struct DoorCull {
        RE::NiPointer<RE::NiNode> root;
        Cell* remote{};
        RE::FormID source{},linked{};
        std::vector<RE::NiPointer<RE::NiAVObject>> visible;
        void Remember(RE::NiAVObject* object) {
            if (!object || object->GetAppCulled()) return;
            visible.emplace_back(object);
            if (auto* node=object->AsNode())
                for (auto& child:node->GetChildren()) Remember(child.get());
        }
        void Capture() {
            if (FrameHooks::loadingSave) return;
            auto* scene=MergedScene();
            if (!scene || scene!=Registered()) return;
            const auto info=Primary();
            if (!info.ready) return;
            auto* ref=RE::TESForm::LookupByID<RE::TESObjectREFR>(info.linkedDoor);
            auto* cell=ref ? ref->GetParentCell() : nullptr;
            auto* player=RE::PlayerCharacter::GetSingleton();
            auto* here=player ? player->GetParentCell() : nullptr;
            if (!here || !here->IsExteriorCell() || !cell || !cell->IsInteriorCell()) return;
            auto* object=Root(cell);
            if (!object || !GuestParent(object->parent,here) || !Quiet(cell)) return;
            auto* camera=RE::Main::WorldRootCamera();
            const auto& street=WindowBank().street;
            const auto it=street.find(cell->GetFormID());
            if (!camera || it==street.end() || !std::ranges::any_of(it->second,[&](const auto& wall) {
                return std::ranges::any_of(wall.panes,[&](const auto& pane) {
                    return LiveViews::inFront(pane,*camera,LiveViews::towerReveal(pane));
                });
            })) return;
            remote=cell;
            source=info.sourceDoor;
            linked=info.linkedDoor;
            root.reset(object);
            Remember(object);
        }
    };
    thread_local DoorCull* doorCull=nullptr;
    struct PaneCull {
        std::vector<RE::NiAVObject*> restore;
        PaneCull() {
            if (!doorCull || !doorCull->root) return;
            const auto info=Primary();
            if (!info.ready || info.sourceDoor!=doorCull->source || info.linkedDoor!=doorCull->linked ||
                Root(doorCull->remote)!=doorCull->root.get() || !Quiet(doorCull->remote) ||
                !Registered() || MergedScene()!=Registered()) return;
            for (auto& n:doorCull->visible) {
                if (!n->GetAppCulled() || !Portal::StreetVista::Under(n.get(),doorCull->root.get())) continue;
                restore.push_back(n.get());
                n->SetAppCulled(false);
            }
        }
        ~PaneCull() { for (auto* n:restore) n->SetAppCulled(true); }
    };

    // Room portals submit their shared geometry. Exclude that holder
    // from direct subtree traversal to avoid submitting it twice.
    struct RoomVisibility {
        std::vector<RE::NiPointer<RE::NiNode>> hidden;
        void Prepare(Cell* cell) {
            auto* root=Root(cell);
            auto* data=root ? cell->GetRuntimeData().loadedData : nullptr;
            auto* graph=data ? data->portalGraph.get() : nullptr;
            if (!graph) return;
            for (const auto& room:graph->rooms) {
                if (!room) continue;
                for (auto* portal:room->portalList) {
                    auto* shared=portal ? portal->portalSharedNode.get() : nullptr;
                    auto* holder=shared ? shared->parent : nullptr;
                    if (!holder || holder==root || holder->GetAppCulled() ||
                        !Portal::StreetVista::Under(holder,root)) continue;
                    hidden.emplace_back(holder);
                    holder->SetAppCulled(true);
                }
            }
        }
        ~RoomVisibility() { for (auto& n:hidden) n->SetAppCulled(false); }
    };

    // Return the borrowed lights to the host's camera after the last pane.
    struct LightState {
        struct Local { RE::BSLight* light; std::uint32_t cull; float dimmer; };
        std::vector<Local> locals;
        RE::NiLight* sun{};
        RE::NiColor diffuse{};
        float fade{};
        RE::NiMatrix3 rotation{};
        void Capture(Scene* scene) {
            auto& data=scene->GetRuntimeData();
            const auto save=[&](const auto& list) {
                for (const auto& l:list) if (l)
                    locals.push_back({l.get(),l->frustrumCull,l->lodDimmer});
            };
            save(data.activeLights);
            save(data.activeShadowLights);
            if (data.sunLight) sun=data.sunLight->light.get();
            if (sun) {
                diffuse=sun->GetLightRuntimeData().diffuse;
                fade=sun->GetLightRuntimeData().fade;
                rotation=sun->local.rotate;
            }
        }
        ~LightState() {
            for (const auto& item:locals) {
                item.light->frustrumCull=item.cull;
                item.light->lodDimmer=item.dimmer;
            }
            if (sun) {
                sun->GetLightRuntimeData().diffuse=diffuse;
                sun->GetLightRuntimeData().fade=fade;
                sun->local.rotate=rotation;
                RE::NiUpdateData update;
                sun->Update(update);
            }
        }
    };

    struct Borrow {
        RE::NiPointer<Scene> scene;
        RE::NiPointer<RE::NiNode> root;
        Cell* local{};
        RE::NiPointer<RE::NiNode> parent;
        std::vector<Cell*> grid;
        Room room{};
        LiveViews::Placement placement;
        bool merged{};
        void Include(Cell* cell) {
            grid.push_back(cell);
            if (merged) placement.roots.emplace_back(Root(cell));
        }

        // Open World may hang the market paving and other persistent
        // statics alongside the nine cells. Never cull the parent branch,
        // which also holds the building the player is standing in.
        void IncludePersistent(Cell* cell) {
            if (!merged || cell->IsInteriorCell()) return;
            auto* world=cell->GetRuntimeData().worldSpace;
            const auto accept=[&](RE::NiAVObject* child) {
                if (!child || child->GetAppCulled() || !SameSpace(child->world,placement.transform)) return;
                if (std::ranges::any_of(placement.roots,[&](const auto& n){ return n.get()==child; })) return;
                if (Portal::StreetVista::Under(RE::BGSTerrainManager::GetLODRoot().get(),child) ||
                    Portal::StreetVista::Under(RE::BGSTerrainManager::GetTreeNode().get(),child)) return;
                auto* node=child->AsNode();
                if (!node) return;
                bool matched=false;
                for (auto& item:node->GetChildren()) {
                    auto* ref=item ? item->GetUserData() : nullptr;
                    if (!ref) continue;
                    if (ref->GetWorldspace()!=world) return;
                    matched=true;
                }
                if (matched) placement.roots.emplace_back(child);
            };
            for (const auto& child:root->parent->GetChildren()) accept(child.get());
            for (const auto& child:scene->GetChildren()) accept(child.get());
        }
        void IncludeGrid(Cell* cell)
        {
            Include(cell);
            if (cell->IsInteriorCell()) return;
            auto* world=cell->GetRuntimeData().worldSpace;
            const auto* at=cell->GetCoordinates();
            if (!world || !at) return;
            for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x) {
                if (!x && !y) continue;
                auto* other=GridCell(world,at->cellX+x,at->cellY+y);
                auto* node=Root(other);
                if (!node || other->GetRuntimeData().worldSpace!=world) continue;
                if (merged ? node->parent==root->parent && SameSpace(node->world,placement.transform) :
                             node->parent==scene.get()) Include(other);
            }
        }
    };

    // A city's persistent statics can hang beside cell3D. They miss the
    // per-cell fade update. Restore the owner's values after the window pass.
    struct StreetVisibility {
        std::vector<std::pair<RE::BSFadeNode*,float>> fades;
        std::vector<std::pair<RE::NiNode*,RE::NiBound>> bounds;
        bool visit(RE::NiAVObject* item,unsigned depth=0) {
            if (!item || item->GetAppCulled() || depth>7) return false;
            if (auto* fade=item->AsFadeNode()) {
                auto* ref=fade->GetUserData();
                auto* base=ref ? ref->GetBaseObject() : nullptr;
                if (!base || !base->Is(RE::FormType::Static,RE::FormType::StaticCollection,RE::FormType::MovableStatic) ||
                    ref->IsDisabled() || ref->IsDeleted()) return false;
                auto& amount=fade->GetRuntimeData().currentFade;
                if (amount!=1.f) {
                    fades.emplace_back(fade,amount);
                    amount=1.f;
                }
                return true;
            }
            auto* node=item->AsNode();
            if (!node) return false;
            auto bound=node->worldBound;
            bool included=false;
            for (const auto& child:node->GetChildren()) {
                if (visit(child.get(),depth+1)) {
                    Portal::MergeBound(bound,child->worldBound);
                    included=true;
                }
            }
            if (included && bound.radius>node->worldBound.radius+.1f) {
                bounds.emplace_back(node,node->worldBound);
                node->worldBound=bound;
            }
            return included;
        }
        void prepare(Scene* scene,const std::vector<Cell*>& cells) {
            for (auto& child:scene->GetChildren()) {
                if (!child || std::ranges::any_of(cells,[&](Cell* cell){return Root(cell)==child.get();})) continue;
                visit(child.get());
            }
        }
        ~StreetVisibility() {
            for (const auto& [node,val]:fades) node->GetRuntimeData().currentFade=val;
            for (const auto& [node,val]:bounds) node->worldBound=val;
        }
    };

    // Skyrim disables collision on the outdoor world during an interior
    // transfer. When 0.15.0 keeps that world attached, its own physics
    // step can run with collision still disabled. Do not step it again.
    bool streetStepEnabled{};
    void ReadStreetPolicy()
    {
        const auto path=std::filesystem::absolute(L"Data\\SKSE\\Plugins\\SeamlessSkyrim.ini");
        streetStepEnabled=GetPrivateProfileIntW(L"Portals",L"bStepExteriorFromInside",0,path.c_str())==1;
        logger::info("Windows NG: Open World outdoor simulation setting {}",streetStepEnabled);
    }

    void CheckStreet(Cell* here,Cell* street,Lifetime& life,const SeamlessDoorInfo& pair)
    {
        if (!streetStepEnabled || life.checked || !here->IsInteriorCell() ||
            !street->IsExteriorCell() || !street->GetCoordinates()) return;
        const auto now=Clock::now();
        if (life.inspectAfter==Clock::time_point{}) {
            life.inspectAfter=now+std::chrono::milliseconds(800);
            return;
        }
        if (now<life.inspectAfter) return;
        life.inspectAfter=now+std::chrono::milliseconds(500);
        auto* physics=street->GetbhkWorld();
        if (!physics) return;
        if (Portal::StreetPhysics::Active(*physics)) {
            life.checked=true;
            return;
        }
        // Pass identifiers only. Reacquire the two spaces on the game
        // thread, after streaming, and reject any change of doorway.
        auto* tasks=SKSE::GetTaskInterface();
        if (!tasks) return;
        tasks->AddTask([localID=here->GetFormID(),remoteID=street->GetFormID(),
                        source=pair.sourceDoor,linked=pair.linkedDoor]() {
            auto* ui=RE::UI::GetSingleton();
            if (FrameHooks::loadingSave || !ui || ui->GameIsPaused() ||
                ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) return;
            auto* player=RE::PlayerCharacter::GetSingleton();
            if (!player || player->GetPlayerRuntimeData().queuedTargetLoc.isValid) return;
            auto* local=player->GetParentCell();
            if (!Attached(local) || !local->IsInteriorCell() || local->GetFormID()!=localID) return;
            const auto door=Primary();
            if (!door.ready || door.sourceDoor!=source || door.linkedDoor!=linked ||
                !PrivateScene(Registered()) || MergedScene()!=Registered()) return;
            auto* cell=RE::TESForm::LookupByID<Cell>(remoteID);
            auto* root=Root(cell);
            if (!root || !cell->IsExteriorCell() || !cell->GetCoordinates() ||
                !Quiet(cell) || !GuestParent(root->parent,local)) return;
            auto* mine=local->GetbhkWorld();
            auto* world=cell->GetbhkWorld();
            if (!world || !mine || mine==world || !Portal::StreetPhysics::Active(*mine) ||
                Portal::StreetPhysics::Active(*world)) return;
            // Respect the global noclip switch. Open World retains its
            // normal ground checks, actor ownership and simulation timing.
            Portal::StreetPhysics::Restore(*world);
            if (Portal::StreetPhysics::Active(*world))
                logger::info("Windows NG: resumed collision on merged street {:08X} from {:08X}",remoteID,localID);
        });
    }



    struct Frame {
        std::array<Borrow,capacity> spaces{};
        std::size_t count{};

        // The load queue is also empty for the first few frames before any
        // requests are issued. Never infer readiness from one empty sample.
        void Collect(Cell* here,const RE::NiPoint3& eye,bool trace)
        {
            const bool street=here->IsExteriorCell();
            const auto now=Clock::now();
            const auto primary=Primary();
            auto* prior=Registered();
            std::array<Lifetime,capacity> current{};
            if (!PrivateScene(prior)) {
                if (trace) logger::info("LW Open World skip cell={:X} reason=no_host_slot",here->GetFormID());
                Reset();
                return;
            }
            for (const auto& f:Portal::Render::NearbyWindows(here,eye,street ? 2800.f : 3600.f)) {
                if (count==capacity) break;
                auto* cell=street ? RE::TESForm::LookupByID<Cell>(f.cell) : Street(f);
                auto* root=Root(cell);
                auto* parent=root ? root->parent : nullptr;
                const auto skip=[&](const char* reason) {
                    if (trace) logger::info("LW Open World skip cell={:X} target={:X} room={:X} scene={} reason={}",
                        here->GetFormID(),cell ? cell->GetFormID() : 0,f.cell,
                        parent && parent->name.c_str() ? parent->name.c_str() : "none",reason);
                };
                if (!cell || cell==here || cell->IsInteriorCell()!=street || !root || !parent) {
                    skip("not_attached"); continue;
                }
                const auto source=street ? f.outside : f.inside;
                const auto linked=street ? f.inside : f.outside;
                const bool active=primary.sourceDoor==source && primary.linkedDoor==linked && source && linked;
                const bool merged=parent->name!="SeamlessPortalScene";
                if (merged && (!active || !primary.ready || MergedScene()!=prior || !GuestParent(parent,here))) {
                    if (trace) logger::info("LW merge wait cell={:X} doors={:X}/{:X} host={:X}/{:X} ready={} slot={} parent={} hidden={}",
                        cell->GetFormID(),source,linked,primary.sourceDoor,primary.linkedDoor,primary.ready,
                        MergedScene()==prior,GuestParent(parent,here),root->GetAppCulled());
                    skip("unverified_owner"); continue;
                }
                auto* scene=merged ? prior : netimmerse_cast<Scene*>(parent);
                if (!PrivateScene(scene) || root->GetAppCulled() || scene->GetAppCulled()) {
                    skip("invalid_scene"); continue;
                }
                const Attachment key{cell->GetFormID(),reinterpret_cast<std::uintptr_t>(scene),
                                     reinterpret_cast<std::uintptr_t>(root),merged};
                const auto old=std::ranges::find(tracked,key,&Lifetime::key);
                auto& life=current[count];
                if (old!=tracked.end()) life=*old;
                else life={key,++sequence};
                auto& borrowed=spaces[count++];
                borrowed.root.reset(root);
                borrowed.scene.reset(scene);
                borrowed.merged=merged;
                if (merged) {
                    borrowed.local=here;
                    borrowed.parent.reset(parent);
                    borrowed.placement.transform=root->world;
                    if (!(root->world.scale>.01f && root->world.scale<100.f) ||
                        !SameSpace(root->world,root->world)) { skip("invalid_transform"); continue; }
                }
                borrowed.IncludeGrid(cell);
                borrowed.IncludePersistent(cell);
                if (trace && merged) logger::info("LW attached roots={} scale={} cell={:X} parent={}",
                    borrowed.placement.roots.size(),root->world.scale,cell->GetFormID(),parent->name.c_str());
                if (!std::ranges::all_of(borrowed.grid,Quiet)) {
                    life.quiet={};
                    life.observations=0;
                    skip("streaming"); continue;
                }
                if (active && (!primary.ready || scene!=prior)) { skip("host_not_ready"); continue; }
                if (!life.ready && !active) {
                    if (!life.observations++) life.quiet=now;
                    if (life.observations<(street ? 3u : 10u) || now-life.quiet<std::chrono::milliseconds(1500)) {
                        skip("settling"); continue;
                    }
                }
                life.ready=true;
                if (merged && !street) CheckStreet(here,cell,life,primary);
                borrowed.room={{source,linked,cell,life.generation},scene,0,&borrowed.grid};
                if (trace) logger::info("LW Open World source={} cell={:X} target={:X} generation={} scene={} cells={}",
                    merged ? "merged" : active ? "primary" : "warm",here->GetFormID(),cell->GetFormID(),
                    life.generation,scene->name.c_str(),borrowed.grid.size());
            }
            tracked=current;
        }
        const LiveViews::Placement* Merged(const Room& room) const {
            for (const auto& b:spaces)
                if (b.merged && b.room.portal.generation==room.portal.generation) return &b.placement;
            return nullptr;
        }
        bool Valid(const Room& room) const
        {
            const auto found=std::ranges::find_if(spaces,[&](const auto& borrow){
                return borrow.room.portal.generation==room.portal.generation && borrow.room.scene==room.scene;
            });
            if (found==spaces.end() || !PrivateScene(Registered()) || !PrivateScene(room.scene) ||
                Root(room.portal.cell)!=found->root.get() || room.scene->GetAppCulled()) return false;
            if (found->merged) {
                auto primary=Primary();
                if (!primary.ready || primary.sourceDoor!=room.portal.sourceDoor ||
                    primary.linkedDoor!=room.portal.linkedDoor || MergedScene()!=room.scene ||
                    Registered()!=room.scene || !GuestParent(found->parent.get(),found->local)) return false;
                for (std::size_t i=0;i<found->grid.size();++i) {
                    auto* cell=found->grid[i];
                    auto* node=Root(cell);
                    if (!node || node!=found->placement.roots[i].get() || node->parent!=found->parent.get() ||
                        !SameSpace(node->world,found->placement.transform) || node->GetAppCulled() || !Quiet(cell))
                        return false;
                }
                for (auto i=found->grid.size();i<found->placement.roots.size();++i) {
                    auto* node=found->placement.roots[i].get();
                    if (!node || (node->parent!=found->parent.get() && node->parent!=room.scene) ||
                        !SameSpace(node->world,found->placement.transform) || node->GetAppCulled()) return false;
                }
                return true;
            }
            return std::ranges::all_of(found->grid,[&](Cell* cell) {
                auto* node=Root(cell);
                return node && node->parent==room.scene && !node->GetAppCulled() && Quiet(cell);
            });
        }
    };
}
