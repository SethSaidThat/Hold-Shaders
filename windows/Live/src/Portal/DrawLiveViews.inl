// SPDX-License-Identifier: GPL-3.0-or-later
// Sample the selection pass, including frames with no live jobs. A weather
// overlay can still be drawn when the room or its interior pane is missing.
struct WindowSkip {
    bool ready{};
    unsigned front{},rejected{},offscreen{},jobs{},overLimit{},failed{};
    const LiveViews::Pane* sample{};
    LiveViews::PlacementFailure failure{};
    const char* checked{"none"};
    const char* mismatch{};

    void report(LiveViews::ID cell,bool street,unsigned limit) const {
        const char* reason=failure.reason;
        if (!reason) {
            if (failed) reason="render_retry";
            else if (overLimit) reason="view_limit";
            else if (offscreen) reason="screen_bounds";
            else if (jobs) return;
            else if (mismatch) reason=mismatch;
            else reason=ready ? "outside_view" : "no_ready_room";
        }
        logger::info("LW skip cell={:X} street={} reason={} checked={} ref={:X} shell={:X} expected={:X} actual={:X} delta={:.6f} ready={} front={} rejected={} offscreen={} jobs={} overLimit={} limit={} failed={}",
            cell,street,reason,checked,
            sample ? sample->ref : 0,sample ? sample->shell : 0,failure.expected,failure.actual,failure.delta,
            ready,front,rejected,offscreen,jobs,overLimit,limit,failed);
    }
};
using WindowSkips=std::map<LiveViews::ID,WindowSkip>;

// Keep the weather on other facades while the portal owner loads a room.
// A locked building retains the game's existing view behind the wet glass.
void DrawStreetWeather(const LiveViews::Bank& bank,const std::vector<LiveViews::Job>& jobs,RE::TESObjectCELL* here,
                       const RE::NiCamera& camera,WindowSkips* skips) {
    using namespace LiveViews;
    const auto* world=here->GetRuntimeData().worldSpace;
    if (!world) return;
    Scope scope;
    const auto eye=camera.world.translate;
    struct Face {const Wall* group; const Pane* window; float distance;};
    std::vector<Face> visible;
    for(const auto& [room,groups]:bank.street) {

        for(const auto& w:groups) {
            if(w.anchor.world!=world->GetFormID() || (w.anchor.center-eye).SqrLength()>2200.f*2200.f) continue;
            for(const auto& p:w.panes) {
                const float distance=(p.center-eye).SqrLength();
                if(distance>1450.f*1450.f || !inFront(p,camera)) continue;
                // Record missing rooms even in dry weather, before the coating test.
                if(skips) {
                    auto& row=(*skips)[room];
                    if(!row.ready) {
                        ++row.front;
                        if(!row.sample) row.sample=&p;
                    }
                }
                if(std::ranges::any_of(jobs,[&](const Job& j){return j.wall==&w && std::ranges::contains(j.visible,&p,&Job::Sheet::window);})) continue;
                const auto s=p.coating();
                if(std::max({s.water,s.drift,s.frost,s.drops})<.006f || !originalPlaced(p)) continue;
                visible.push_back({&w,&p,distance});
            }
        }
    }
    if(visible.empty() || !EnsureOwnTargets()) return;
    std::stable_sort(visible.begin(),visible.end(),[](const Face& a,const Face& b){return a.distance<b.distance;});
    if(visible.size()>24) visible.resize(24);
    coatOnly=true;
    for(const auto& f:visible) {
        wall=f.group;
        pane=f.window;
        DrawDoorQuad(Active{});
    }
    static std::chrono::steady_clock::time_point next{};
    const auto now=std::chrono::steady_clock::now();
    if(bank.trace && now>=next) {
        next=now+std::chrono::seconds(2);
        const auto& first=*visible.front().window;
        const auto s=first.coating();
        logger::info("LW street weather cell={:X} shell={:X} count={} wet={:.3f} frost={:.3f}",
                     first.cell,first.shell,visible.size(),s.water,s.frost);
    }
}

// LightScene slot 3 and actor visibility must refer to the same space as
// the room camera. The actual interactive doorway stays with its owner.
// In High Hrothgar the tower and its floor can hang directly under the
// remote scene. Skyrim leaves their fade at zero when the view comes
// from the neighbouring cell. Borrow full opacity only for that draw.
struct CourtyardTower {
    struct Member {
        RE::NiPointer<RE::BSFadeNode> node;
        float original{};
    };
    std::array<Member,2> parts{};
    explicit CourtyardTower(RE::ShadowSceneNode* scene) {
        if (!Portal::LightScene::IsOurs(scene)) return;
        constexpr std::array<RE::FormID,2> ids{0x84A22,0x90E90};
        for (size_t i=0;i<ids.size();++i) {
            auto* ref=RE::TESForm::LookupByID<RE::TESObjectREFR>(ids[i]);
            if (!ref || ref->IsDisabled() || ref->IsDeleted()) continue;
            auto* base=ref->GetBaseObject();
            if (!base || !base->Is(RE::FormType::Static)) continue;
            auto* object=ref->Get3D();
            if (!object || object->parent!=scene || object->GetAppCulled()) continue;
            auto* fade=object->AsFadeNode();
            if (!fade) continue;
            auto& current=fade->GetRuntimeData().currentFade;
            if (current>=1.f) continue;
            parts[i].node.reset(fade);
            parts[i].original=current;
            current=1.f;
        }
    }
    ~CourtyardTower() {
        for (const auto& part:parts) {
            if (part.node) part.node->GetRuntimeData().currentFade=part.original;
        }
    }
    CourtyardTower(const CourtyardTower&)=delete;
    CourtyardTower& operator=(const CourtyardTower&)=delete;
};

LiveViews::Bank& WindowBank();
#include "OpenWorldViews.inl"

struct WindowPass {
    RE::ShadowSceneNode* prior{};
    RE::ShadowSceneNode* selected{};
    bool shared{};
    std::vector<RE::TESObjectCELL*> cells;
    OpenWorldViews::StreetVisibility visibility;
    OpenWorldViews::RoomVisibility rooms;
    OpenWorldViews::LightState lights;
    explicit WindowPass(const Portal::Manager::WindowRoom& room,const LiveViews::Placement* placement) {
        if(!room.scene) return;
        if(room.grid) cells=*room.grid;
        else cells.push_back(room.portal.cell);
        shared=Portal::Render::OpenWorldActive();
        selected=room.scene;
        prior=Portal::LightScene::Get();
        if (shared && (!OpenWorldViews::PrivateScene(prior) || prior!=OpenWorldViews::Registered())) {
            prior=nullptr;
            return;
        }
        if (shared) lights.Capture(selected);
        if (placement && room.portal.cell->IsInteriorCell()) rooms.Prepare(room.portal.cell);
        if (shared && room.portal.cell->IsExteriorCell()) {
            if (!placement) visibility.prepare(selected,cells);
            else for (std::size_t i=cells.size();i<placement->roots.size();++i) visibility.visit(placement->roots[i].get());
        }
        if (prior!=selected) Portal::LightScene::Show(selected);
        if (!shared) Portal::LightOcclusion::SetWindowSlot(room.slot);
        LiveViews::actors=&cells;
        LiveViews::placement=placement;
    }
    ~WindowPass() {
        if(prior) {
            LiveViews::actors=nullptr;
            LiveViews::placement=nullptr;
            if (!shared) Portal::LightOcclusion::SetWindowSlot(0);
            if (prior!=selected && (!shared || OpenWorldViews::Registered()==selected))
                Portal::LightScene::Show(prior);
        }
    }
};

// A wall's live target is consumed here, before RenderPortal borrows it again.
LiveViews::Bank& WindowBank()
{
    static LiveViews::Bank data;
    return data;
}

// Keep both streets mutually exclusive. A moved or replaced wall cannot
// borrow the survey of its counterpart in the other world.
static bool MatchingMeaderyShell(Portal::MeaderyGlass::Shell shell, RE::TESWorldSpace* world)
{
    if (!shell.ref) return false;
    auto* ref=RE::TESForm::LookupByID<RE::TESObjectREFR>(shell.ref);
    auto* base=ref ? ref->GetBaseObject() : nullptr;
    return base && base->GetFormID()==shell.base && ref->GetParentCell() &&
        ref->GetWorldspace()==world && !ref->IsDisabled() && ref->Get3D() &&
        (ref->GetPosition()-RE::NiPoint3{shell.x,-96046.f,11136.f}).Length()<.5f &&
        (ref->GetAngle()-RE::NiPoint3{0.f,0.f,1.57079637f}).Length()<.002f &&
        std::abs(ref->GetScale()-1.f)<.002f;
}

// F3726, logging only: the window in the middle of the screen, how far it is, and why it does or doesn't show its view.
// Twice a second at most looked up, and one line only when the window or the reason is another.
template <class Rooms,class Jobs>
void NoteLookedAt(const Rooms& rooms,const Jobs& jobs,const std::set<const LiveViews::Pane*>& leftOut,
    const std::set<LiveViews::ID>& ready,const RE::NiCamera& camera,LiveViews::ID here,bool street) {
    static std::chrono::steady_clock::time_point next{};
    static std::pair<LiveViews::ID,const char*> last{};
    static unsigned lines=0;
    const auto now=std::chrono::steady_clock::now();
    if(now<next || lines>=2000) return;
    next=now+std::chrono::milliseconds(500);
    const auto& r=camera.world.rotate.entry;
    const LiveViews::Point forward{r[0][0],r[1][0],r[2][0]};
    const auto& eye=camera.world.translate;
    const LiveViews::Pane* seen=nullptr;
    LiveViews::ID space=0;
    float best=.985f; const float most=6000.f; // within ten degrees of the middle
    for(const auto& [id,groups]:rooms) {
        if(!street && id!=here) continue;
        for(const auto& group:groups) for(const auto& window:group.panes) {
            const auto d=window.center-eye;
            const float length=d.Length();
            if(length<1.f || length>most) continue;
            const float angle=d.Dot(forward)/length;
            if(angle>best) { best=angle; seen=&window; space=id; }
        }
    }
    if(!seen) return;
    const auto d=seen->center-eye;
    bool drawn=false;
    for(const auto& job:jobs) for(const auto& [window,lift]:job.visible) drawn|=window==seen;
    const Portal::LookedAt::Window window{d.Length(),d.Dot(seen->normal),ready.contains(space),drawn,leftOut.contains(seen)};
    const char* why=Portal::LookedAt::Why(window);
    if(last==std::pair{seen->ref,why}) return;
    last={seen->ref,why};
    ++lines;
    logger::info("windows: looking at window {:X} of {:X} from {:.0f} units, {}: {}",seen->ref,space,window.distance,street ? "street" : "inside",why);
}

void DrawLiveViews()
{
    using namespace LiveViews;
    auto* player=RE::PlayerCharacter::GetSingleton();
    auto* here=player ? player->GetParentCell() : nullptr;
    if (!here) return;
    auto& bank=WindowBank();
    if (bank.rooms.empty()) return;
    const float step=storm.tick();
    const auto cell=here->GetFormID();
    const bool street=!here->IsInteriorCell();
    std::optional<WindowSkips> skips;
    if(bank.trace) {
        static std::chrono::steady_clock::time_point next{};
        const auto now=std::chrono::steady_clock::now();
        if(now>=next) {
            next=now+std::chrono::seconds(2);
            skips.emplace();
            if(!street) skips->try_emplace(cell);
        }
    }
    const auto stopped=[&](const char* reason) {
        if(skips) logger::info("LW skip cell={:X} street={} reason={}",cell,street,reason);
    };
    if (street) {
        bank.update(0,player->GetPosition(),step);
    } else {
        const auto room=bank.rooms.find(cell);
        if(room==bank.rooms.end() || room->second.empty()) { stopped("unmapped_cell"); return; }
        bank.update(cell,room->second.front().anchor.outside,step);
    }
    const bool shared=Portal::Render::OpenWorldActive();
    if (lightDebug.skipPortalPass || lightDebug.skipComposite || (!shared && !Portal::Manager::Enabled())) {
        stopped(lightDebug.skipPortalPass ? "pass_off" : lightDebug.skipComposite ? "composite_off" : "manager_off");
        return;
    }
    auto* camera=RE::Main::WorldRootCamera();
    if (!camera) { stopped("no_camera"); return; }
    Scope scope;
    std::vector<Job> jobs;
    const auto& rooms=street ? bank.street : bank.rooms;
    std::set<ID> ready;
    const auto add=[&](const Portal::Manager::WindowRoom& room) {
        const auto& active=room.portal;
        if(!active.cell || active.cell->IsInteriorCell()!=street) return;
        const auto it=rooms.find(street ? active.cell->GetFormID() : cell);
        if(it==rooms.end()) return;
        auto* row=skips ? &(*skips)[it->first] : nullptr;
        if(row) row->ready=true;
        ready.insert(it->first);
        const auto placed=[&](const Pane& target,const Pane& window,float* lift=nullptr) {
            auto* failure=row && !row->failure.reason ? &row->failure : nullptr;
            if(originalPlaced(target,failure,lift)) return true;
            if(row) {
                ++row->rejected;
                if(failure) {
                    row->sample=&window;
                    row->checked=target.inside ? "shell" : "interior";
                }
            }
            return false;
        };
        const auto start=jobs.size();
        for (const auto& group:it->second) {
            const auto& origin=group.anchor;
            RE::TESWorldSpace* counterpart=nullptr;
            if (street) {
                auto* world=here->GetRuntimeData().worldSpace;
                if (!world || world->GetFormID()!=origin.world) {
                    if(row) row->mismatch="street_world";
                    continue;
                }
            } else if (origin.linked!=active.linkedDoor || origin.door!=active.sourceDoor) {
                // A different door on the same building may become nearest.
                auto* linked=RE::TESForm::LookupByID<RE::TESObjectREFR>(origin.linked);
                auto* world=active.cell->GetRuntimeData().worldSpace;
                if (!linked || !world || linked->GetWorldspace()!=world) {
                    if (cell!=Portal::MeaderyGlass::Room || !world) {
                        if(row) row->mismatch="door_world";
                        continue;
                    }
                    counterpart=world;
                }
            }
            Job job;
            job.wall=&group;
            job.room=room;
            for (const auto& window:group.panes) {
                const float reveal=towerReveal(window);
                if (!inFront(window,*camera,reveal)) continue;
                if (counterpart) {
                    const auto shell=Portal::MeaderyGlass::Counterpart(cell,window.ref,window.door,window.linked,
                        active.sourceDoor,active.linkedDoor,counterpart->GetFormID());
                    if (!MatchingMeaderyShell(shell,counterpart)) {
                        if(row) row->mismatch="door_world";
                        continue;
                    }
                }
                if(row) ++row->front;
                float lift=0.f;
                if (!placed(window,window,&lift) || (window.inside && !placed(*window.inside,window))) continue;
                lift=std::max(lift,reveal);
                pane=&window;
                paneLift=lift;
                const auto bounds=DoorwayOnScreen(active);
                pane=nullptr;
                paneLift=0.f;
                if (!bounds) { if(row) ++row->offscreen; continue; }
                const auto& r=*bounds;
                auto& all=job.rect;
                all={std::min(all[0],r[0]),std::max(all[1],r[1]),std::min(all[2],r[2]),std::max(all[3],r[3])};
                job.area+=(r[1]-r[0])*(r[3]-r[2]);
                job.visible.push_back({&window,lift});
            }
            if (!job.visible.empty()) {
                if(row) ++row->jobs;
                jobs.push_back(std::move(job));
            }
        }
        // Give each visible building its largest group first. A facade
        // with four orientations must not crowd out its neighbours.
        if(jobs.size()>start) {
            auto largest=std::max_element(jobs.begin()+start,jobs.end(),
                [](const Job& a,const Job& b){return a.area<b.area;});
            largest->first=true;
        }
    };
    std::optional<OpenWorldViews::Frame> borrowed;
    if (shared) {
        borrowed.emplace();
        borrowed->Collect(here,camera->world.translate,skips.has_value());
        for (const auto& space:borrowed->spaces)
            if (space.room.scene) add(space.room);
    } else {
        const auto active=Portal::Manager::ActivePortal();
        if(active && Portal::Manager::PortalPassShown()) add({*active,nullptr,0});
        if(street || cell==0x138CD) {
            for(const auto& extra:Portal::Manager::WarmWindows()) add(extra);
        }
        if(!street && !active) {
            if(const auto outside=Portal::Manager::WindowStreet()) add({*outside,nullptr,0});
        }
    }
    std::stable_sort(jobs.begin(),jobs.end(),[](const Job& a,const Job& b){
        return a.first==b.first ? a.area>b.area : a.first;
    });
    std::set<const LiveViews::Pane*> leftOut;
    if(jobs.size()>bank.limit) {
        if(skips) for(size_t i=bank.limit;i<jobs.size();++i) {
            auto& row=(*skips)[jobs[i].wall->anchor.cell];
            ++row.overLimit;
            if(!row.sample) row.sample=jobs[i].visible.front().window;
        }
        for(size_t i=bank.limit;i<jobs.size();++i) for(const auto& [window,lift]:jobs[i].visible) leftOut.insert(window);
        jobs.resize(bank.limit);
    }
    NoteLookedAt(rooms,jobs,leftOut,ready,*camera,cell,street);
    // F3559: the rooms these windows show keep their physics; what drawing them takes is counted.
    struct Cost {
        std::chrono::steady_clock::time_point from{std::chrono::steady_clock::now()};
        int views;
        ~Cost() {
            Portal::windowCost.Views(views,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-from).count(),
                static_cast<int>(windowShadows.pairs),windowShadows.ms);
            windowShadows={};
        }
    } cost{.views=static_cast<int>(jobs.size())};
    windowShadows={};
    for(const auto& job:jobs) {
        if(job.room.portal.cell) Portal::windowCost.Drawn(job.room.portal.cell->GetFormID(),
            std::chrono::duration<double>(cost.from.time_since_epoch()).count());
    }
    if(street) DrawStreetWeather(bank,jobs,here,*camera,skips ? &*skips : nullptr);
    const auto reportSkips=[&]() {
        if(!skips) return;
        if(skips->empty()) stopped("no_nearby_view");
        for(const auto& [id,row]:*skips) row.report(id,street,bank.limit);
    };
    if(jobs.empty()) { reportSkips(); return; }
    if(!EnsureOwnTargets()) { stopped("no_targets"); reportSkips(); return; }
    // Group by generation to avoid switching light scenes between walls
    // of the same building. The main door needs no scene override.
    std::stable_sort(jobs.begin(),jobs.end(),[](const Job& a,const Job& b){
        return a.room.portal.generation<b.room.portal.generation;
    });
    // The near end of what a wall's camera draws, before Open World's scale.
    const auto nearOf=[&](const Job& job) {
        const auto& r=camera->world.rotate.entry;
        const Point forward{r[0][0],r[1][0],r[2][0]};
        const auto& w=*job.wall;
        const bool plane=lightDebug.communityShaders &&
            ::Render::Backend::CutsPortalShader(RE::BSShader::Type::Lighting) && !w.anchor.greatHall();
        float closest=std::numeric_limits<float>::max(), furthest=0.f;
        for(const auto& [window,lift]:job.visible) for(const auto& corner:window->corners(lift)) {
            const float z=(corner-camera->world.translate).Dot(forward)*w.mapping.scale;
            closest=std::min(closest,z);
            furthest=std::max(furthest,z);
        }
        // With no shader clip the camera still has to hide the opaque wall.
        const float wallDistance=(w.anchor.outside-w.mapping*camera->world.translate).Dot(w.anchor.outward);
        return plane ? closest-1.f : wallInset(w.anchor)+(street ? furthest : wallDistance);
    };
    // F2599: the walls that look into the street the same way share the sun's shadow maps. Each used to draw both
    // again, up to twelve a frame. Next to each other in the list, since there is one pair of maps.
    std::vector<Portal::WindowShadows::Shared> shades;
    if(!street && SunShadowSlice().Known()) {
        const auto& frustum=camera->GetRuntimeData2().viewFrustum;
        const Portal::WindowShadows::Sides sides{frustum.fLeft,frustum.fRight,frustum.fBottom,frustum.fTop};
        const float most=std::min(1024.f,SunShadowDistance()*.25f);
        for(auto first=jobs.begin();first!=jobs.end();) {
            const auto last=std::find_if(first,jobs.end(),[&](const Job& j){return j.room.portal.generation!=first->room.portal.generation;});
            const auto* placed=borrowed ? borrowed->Merged(first->room) : nullptr;
            std::vector<Portal::WindowShadows::View> views;
            for(auto job=first;job!=last;++job) {
                const auto at=(placed ? placed->transform*job->wall->mapping : job->wall->mapping)*camera->world;
                const auto& e=at.rotate.entry;
                views.push_back({{at.translate.x,at.translate.y,at.translate.z},{e[0][0],e[1][0],e[2][0]},{e[0][1],e[1][1],e[2][1]},
                    {e[0][2],e[1][2],e[2][2]},std::max(frustum.fNear,nearOf(*job))*(placed ? placed->transform.scale : 1.f)});
            }
            const auto groups=Portal::WindowShadows::Groups(views,sides,most,SunShadowDistance(),SunShadowSlice().Share());
            for(int g=0;std::ranges::contains(groups,g);++g) {
                std::vector<Portal::WindowShadows::View> members;
                for(size_t i=0;i<views.size();++i) if(groups[i]==g) members.push_back(views[i]);
                const auto fit=Portal::WindowShadows::Fit(members,sides);
                if(!fit) continue;
                for(size_t i=0,k=0;i<views.size();++i) if(groups[i]==g) {
                    first[i].shadows=static_cast<int>(shades.size());
                    first[i].behind=fit->behind[k++];
                }
                shades.push_back(*fit);
            }
            std::stable_sort(first,last,[](const Job& a,const Job& b){return a.shadows<b.shadows;});
            first=last;
        }
    }
    static auto nextTrace=std::chrono::steady_clock::time_point{};
    const auto now=std::chrono::steady_clock::now();
    const bool trace=bank.trace && now>=nextTrace;
    if(trace) nextTrace=now+std::chrono::milliseconds(500);
    std::optional<WindowPass> pass;
    std::uint32_t generation=UINT32_MAX;
    for (const auto& job:jobs) {
        const auto& destination=job.room.portal;
        if (pass && generation!=destination.generation) pass.reset();
        if (borrowed && !borrowed->Valid(job.room)) {
            if (trace) logger::info("LW Open World skip cell={:X} target={:X} reason=scene_changed",
                cell,destination.cell->GetFormID());
            continue;
        }
        if(!pass || generation!=destination.generation) {
            pass.emplace(job.room,borrowed ? borrowed->Merged(job.room) : nullptr);
            generation=destination.generation;
            if(trace && street) logger::info("LW building cell={:X} generation={} slot={} weather={:X} frame={}",
                destination.cell->GetFormID(),generation,job.room.slot,storm.weather,now.time_since_epoch().count());
        }
        if (borrowed && (!pass->prior || OpenWorldViews::Registered()!=job.room.scene)) {
            if (trace) logger::info("LW Open World skip cell={:X} target={:X} reason=slot_changed",
                cell,destination.cell->GetFormID());
            continue;
        }
        std::optional<CourtyardTower> tower;
        if (!street && here->GetFormID()==0x87764)
            tower.emplace(Portal::LightScene::Get());
        // RenderPortal swaps its two targets. Keep the last real doorway
        // intact for its own snapshot, even if a second wall or a retry follows.
        struct PreserveDoor {
            int index=shownTargets;
            float nearZ=portalNear, farZ=portalFar;
            void restore() const {shownTargets=index; portalNear=nearZ; portalFar=farZ;}
            ~PreserveDoor(){restore();}
        } keep;
        wall=job.wall;
        pane=nullptr;
        windowNear=nearOf(job);
        const auto* shade=job.shadows>=0 ? &shades[job.shadows] : nullptr;
        if (windowShadows.fit!=shade) {
            windowShadows.fit=shade;
            windowShadows.drawn=false;
        }
        windowShadows.behind=job.behind;
        RenderPortal(destination,job.rect,std::nullopt,false);
        if (freedPassesThisSubmit) {
            keep.restore();
            windowShadows.drawn=false;
            RenderPortal(destination,job.rect,std::nullopt,false);
            if (freedPassesThisSubmit) {
                if(skips) {
                    auto& row=(*skips)[job.wall->anchor.cell];
                    ++row.failed;
                    if(!row.sample) row.sample=job.visible.front().window;
                }
                continue;
            }
        }
        for (const auto& [window,lift]:job.visible) {
            pane=window;
            paneLift=lift;
            DrawDoorQuad(destination);
            if (borrowed && trace) logger::info("LW Open World live draw cell={:X} target={:X} ref={:X} generation={} scene={}",
                cell,destination.cell->GetFormID(),window->ref,generation,job.room.scene->name.c_str());
            paneLift=0.f;
            if (trace) {
                const auto s=window->coating();
                logger::info("LW view cell={:X} ref={:X} wall={:X} count={} passes={} scale={:.3f} weather={:X} rain={:.3f} snow={:.3f} exposure={:.3f}/{:.3f} drops={:.3f} wet={:.3f} bank={:.3f} frost={:.3f} street={} xyz={:.2f},{:.2f},{:.2f}",
                    window->cell,window->ref,wall->anchor.ref,job.visible.size(),jobs.size(),wall->mapping.scale,
                    storm.weather,storm.target.rain,storm.target.snow,window->cover.rain,window->cover.snow,
                    s.drops,s.water,s.drift,s.frost,street,window->center.x,window->center.y,window->center.z);
            }
        }
        pane=nullptr;
    }
    reportSkips();
}
