#include "Portal/NpcTravel.h"
#include <RE/P/Pathing.h>
#include <RE/F/FindTriangleForLocationFilterCheckDeltaZ.h>
#include <RE/B/BSPathingLocation.h>
#include <RE/B/BSNavmeshInfoMap.h>
#include "Portal/ActorScope.h"
#include "Portal/WalkHandoff.h"
#include "Portal/StreetGround.h"
#include "Portal/TimeSkip.h"
#include "Portal/PortalRender.h"
#include "Render/Backend.h"

#include "Portal/DoorPair.h"
#include "Portal/DoorUse.h"
#include "Portal/RemoteCell.h"

#include "FrameHooks.h"
#include "Hooks.h"

namespace
{
	namespace Scope = Portal::ActorScope;
	using Portal::ActorPolicy::Passage;
	using Portal::ActorPolicy::Space;
	using Portal::WalkHandoff::Access;
	using Portal::WalkHandoff::Footing;

	// Recheck both ends on the main thread. The NPC's package moved
	// the actor, not this code. A stale view must never authorize a move.
	Access DoorAccess(const Passage& pair, bool passable)
	{
		if (!pair.Valid() || !pair.generation || !Portal::Manager::WindowGeneration(pair.generation))
			return Access::Invalid;
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* here = player ? player->GetParentCell() : nullptr;
		if (!here || !here->IsAttached() || Scope::SpaceOf(here) != pair.here) return Access::Invalid;
		const auto end = [](RE::FormID id, Space expected) -> RE::TESObjectREFR* {
			auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
			auto* cell = ref ? ref->GetParentCell() : nullptr;
			if (!cell || !cell->IsAttached() || Scope::SpaceOf(cell) != expected || !cell->GetbhkWorld() ||
				!ref->Get3D() || ref->IsDeleted() || ref->IsDisabled()) return nullptr;
			return ref;
		};
		auto* source = end(pair.door, pair.here);
		auto* linked = end(pair.linked, pair.there);
		if (!source || !linked) return Access::Invalid;
		const auto pointsTo = [](RE::TESObjectREFR* door, RE::TESObjectREFR* other) {
			auto* extra = door->extraList.GetByType<RE::ExtraTeleport>();
			return extra && extra->teleportData && extra->teleportData->linkedDoor.get().get() == other;
		};
		return Portal::WalkHandoff::CheckDoor(true, pointsTo(source, linked) && pointsTo(linked, source),
			source->IsActivationBlocked() || linked->IsActivationBlocked(),
			source->IsLocked() || linked->IsLocked(), passable);
	}

	// An NPC whose path reaches a door first plays the activate action aimed at it (stops, reaches
	// for the handle) and opens the door only when that animation says so; when no such idle starts,
	// the engine opens the door at once. Through a doorway standing open there is no handle to reach
	// for, so no idle starts; a shut one opens as the NPC reaches for it (DoorUse), as a door does.
	struct DoorIdleHook
	{
		static bool Thunk(RE::AIProcess* a_process, RE::Actor* a_actor, std::uint32_t a_action, RE::TESBoundObject* a_object, RE::TESObjectREFR* a_door)
		{
			if (Portal::timeSkip.Suspended() || !a_door || !a_actor ||
				a_door->IsActivationBlocked() || a_door->IsDisabled() || a_door->IsDeleted() ||
				!Scope::Belongs(a_actor, a_actor->GetParentCell()) ||
				Scope::SpaceOf(a_door->GetParentCell()) != Scope::SpaceOf(a_actor->GetParentCell())) {
				return func(a_process, a_actor, a_action, a_object, a_door);
			}
			const auto id = a_door->GetFormID();
			const bool open = Portal::DoorUse::StandsOpen(id);
			const bool lockedPanel = Portal::DoorUse::OpenButLocked(id);
			if (a_actor->IsPlayerTeammate() && (lockedPanel || (open && a_door->IsLocked()))) {
				logger::info("portal: companion {:08X} skips handle of open panel {:08X} during lock change", a_actor->GetFormID(), id);
				return false;
			}
			if (a_door->IsLocked()) return func(a_process, a_actor, a_action, a_object, a_door);
			if (open) {
				logger::info("portal: {} goes through the open door {:08X} without reaching for it", a_actor ? a_actor->GetDisplayFullName() : "?", a_door->GetFormID());
				return false;
			}
			if (a_actor->IsPlayerTeammate())
				logger::info("portal: companion {:08X} reaches for closed door {:08X}", a_actor->GetFormID(), id);
			Portal::DoorUse::NoteActorUse(a_door->GetFormID());
			return func(a_process, a_actor, a_action, a_object, a_door);
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	// The NPCs being walked through a doorway (UpdateWalks) and their pace. The animation graph's
	// Speed isn't a variable anyone sets: each graph update pulls it from the actor's movement
	// through a channel (ActorSpeedChannel), and the AI stands still meanwhile, so the NPC slid
	// through the doorway with its legs still, whatever was written into Speed.
	std::mutex                                 pacedLock;
	std::vector<std::pair<RE::Actor*, float>> paced;

	struct SpeedChannelHook
	{
		static void Thunk(RE::BSAnimationGraphChannel* a_this, bool a_arg)
		{
			func(a_this, a_arg);
			auto*            actor = *reinterpret_cast<RE::Actor**>(reinterpret_cast<std::uintptr_t>(a_this) + 0x28);  // set by its constructor (ID 37984)
			std::scoped_lock lock(pacedLock);
			if (const auto it = std::ranges::find(paced, actor, &std::pair<RE::Actor*, float>::first); it != paced.end()) {
				a_this->value = std::bit_cast<std::uint32_t>(it->second);
			}
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	struct Seen
	{
		Space        space;
		RE::ActorHandle actor;
		RE::NiPoint3 position;
		float        heading;
		float        speed;  // the animation graph's Speed: its pace, walking or running
	};

	std::unordered_map<RE::FormID, Seen> lastFrame;
	// A reload of the same door creates a different attachment generation.
	std::vector<Passage> lastFrameDoors;
	std::vector<std::pair<RE::FormID, std::chrono::steady_clock::time_point>> shownCells;
	std::uint32_t                        carried = 0;
	std::string                          lastCarried = "none";

	// An NPC using a load door stops a good metre in front of it, reaches for the door, and is put
	// at the marker behind it: in an open doorway that is a pause and then a jump of a metre and
	// a half. After the engine's transition the NPC is put back where it stood (as seen through
	// the doorway) and walked the rest of the way by us, in a straight line through the doorway.
	struct Walk
	{
		RE::ActorHandle actor;
		RE::FormID      door;  // in the player's space
		RE::NiPoint3    from, to;
		float           heading;
		float           gravity;
		bool            fromRest{};
		bool            wentIn = false;
		float           crossAt = 0.0f;  // fraction of the way at which the door plane is passed
		bool            crossed = false;
		float           speed;  // units per second, and the animation graph's Speed meanwhile
		Passage         passage;
		Space           destination;
		RE::NiPoint3    last;
		RE::bhkCharacterController* held{};  // identity only, never dereferenced
		Portal::WalkHandoff::Stride stride{};
		RE::ActorHandle ahead{};
		RE::NiPoint3 native{};
		bool tandem{};
		float strideAt{}, covered{}, stopped{};
		Footing floor{};
		Portal::WalkHandoff::PawCycle paws{};
		bool canine{}, reserved{};
		bool waiting{};
		float waited{};
		Portal::WalkHandoff::LandingStance stance{};
		// "last" is the rendered pose. The incoming physics controller must
		// stay on the room's navigation mesh even while that pose is outside.
		bool projected{};
		RE::NiPoint3 landing{};
		RE::NiPoint3 Physical() const { return projected ? landing : last; }
	};
	std::vector<Walk> walks;

	struct ArrivalMask
	{
		Passage passage{};
		RE::NiPoint3 center{}, normal{};
		float depth{};
		std::unordered_set<const RE::BSGeometry*> shapes;
		void Clear()
		{
			depth = 0.f;
			shapes.clear();
		}
	};
	ArrivalMask arrivalMask;

	// Each NPC carried through, for a few seconds after its walk: logged if it drops well below
	// where the walk ended (route checks look for "fell").
	struct Arrival
	{
		RE::ActorHandle                       actor;
		RE::FormID                            door;
		std::optional<float>                  z;  // where the walk ended
		float                                 lowest = 0.0f;
		std::chrono::steady_clock::time_point until;
	};
	std::vector<Arrival> arrivals;
	constexpr float      kFallen = 40.0f;

	bool Walking(RE::Actor* a_actor)
	{
		return std::ranges::any_of(walks, [&](const Walk& a_walk) { return a_walk.actor.get().get() == a_actor; });
	}

	void WatchArrivals()
	{
		const auto now = std::chrono::steady_clock::now();
		std::erase_if(arrivals, [&](Arrival& a_arrival) {
			auto actor = a_arrival.actor.get();
			if (!actor || !actor->Get3D()) {
				return true;
			}
			if (Walking(actor.get())) {
				return false;
			}
			const float z = actor->GetPositionZ();
			if (!a_arrival.z) {
				a_arrival.z = a_arrival.lowest = z;
				a_arrival.until = now + std::chrono::seconds(3);
			}
			a_arrival.lowest = std::min(a_arrival.lowest, z);
			if (now < a_arrival.until) {
				return false;
			}
			if (*a_arrival.z - a_arrival.lowest > kFallen) {
				logger::info("portal: {} fell {:.0f} units after it was carried through the door {:08X}", actor->GetDisplayFullName(), *a_arrival.z - a_arrival.lowest, a_arrival.door);
			}
			return true;
		});
	}

	// The engine fades an NPC out in front of a load door (half a second, standing still), moves
	// it when it has gone, and fades it in again behind the door: with the doorway open, someone
	// dissolving on the porch and forming again inside. The fade-out is cut short (the move then
	// follows at once), the fade-in is cancelled, and around their passage these actors are drawn
	// fully opaque whatever the engine's fade says.
	struct Visible
	{
		RE::ActorHandle actor;
		Space space;
		std::chrono::steady_clock::time_point until;
	};
	std::unordered_map<RE::FormID, Visible> keptVisible;

	void KeepVisible(RE::Actor* a_actor)
	{
		keptVisible[a_actor->GetFormID()] = { a_actor->GetHandle(), Scope::SpaceOf(a_actor->GetParentCell()),
			std::chrono::steady_clock::now() + std::chrono::milliseconds(2500) };
	}

	void UpdateVisible()
	{
		const auto now = std::chrono::steady_clock::now();
		std::erase_if(keptVisible, [&](const auto& a_entry) {
			const auto& sight = a_entry.second;
			auto actor = sight.actor.get();
			auto* cell = actor ? actor->GetParentCell() : nullptr;
			if (now > sight.until || !Scope::Belongs(actor.get(), cell) || Scope::SpaceOf(cell) != sight.space) {
				return true;
			}
			auto* object = actor->Get3D();
			if (!object) {
				return false;
			}
			auto* process = actor->GetActorRuntimeData().currentProcess;
			if (auto* high = process ? process->high : nullptr; high && (high->fadeState == RE::HighProcessData::FADE_STATE::kTeleportIn || high->fadeState == RE::HighProcessData::FADE_STATE::kIn)) {
				high->fadeState = RE::HighProcessData::FADE_STATE::kNormal;
				high->fadeAlpha = 1.0f;
			}
			actor->SetAlpha(1.0f);
			RE::BSVisit::TraverseScenegraphObjects(object, [](RE::NiAVObject* a_object) {
				if (auto* fade = a_object->AsFadeNode()) {
					fade->GetRuntimeData().currentFade = 1.0f;
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			return false;
		});
	}
	constexpr float   kWalkSpeed = 90.0f;

	// A second follower can arrive before the first clears the marker.
	// Only shorten that last step over real ground on the destination side.
	float Height(RE::TESObjectCELL* cell, const RE::NiPoint3& p)
	{
		auto* world = cell ? cell->GetbhkWorld() : nullptr;
		if (!world || !cell->IsAttached() || !Scope::ValidPosition(p)) return Footing::miss;
		const float scale = RE::bhkWorld::GetWorldScale();
		RE::bhkPickData pick;
		pick.rayInput.from = RE::hkVector4(p.x * scale, p.y * scale, (p.z + 36.f) * scale, 0.f);
		pick.rayInput.to = RE::hkVector4(p.x * scale, p.y * scale, (p.z - 64.f) * scale, 0.f);
		pick.rayInput.filterInfo.SetCollisionLayer(RE::COL_LAYER::kCharController);
		RE::BSReadLockGuard lock(world->worldLock);
		if (!world->PickObject(pick) || !pick.rayOutput.HasHit() || !pick.rayOutput.rootCollidable ||
		    !(pick.rayOutput.normal.quad.m128_f32[2] >= .65f)) return Footing::miss;
		const auto& collider = *pick.rayOutput.rootCollidable;
		if (static_cast<unsigned>(collider.GetCollisionLayer()) == 15u) return Footing::miss;
		auto* owner = RE::TESHavokUtilities::FindCollidableRef(collider);
		if (!owner || (!owner->As<RE::Actor>() && owner->GetBaseObject() && !owner->GetBaseObject()->Is(RE::FormType::Door)))
			return p.z+36.f-100.f*pick.rayOutput.hitFraction;
		return Footing::miss;
	}

	// A single flight of stairs can straddle two exterior cells. Query the
	// cell under the foot, never the player's cell across the boundary.
	RE::TESObjectCELL* FloorCell(RE::TESObjectCELL* cell, const RE::NiPoint3& at)
	{
		if (!cell || !cell->IsAttached() || !Scope::ValidPosition(at)) return nullptr;
		if (cell->IsInteriorCell()) return cell;
		auto* tes = RE::TES::GetSingleton();
		auto* grid = tes ? tes->GetCell(at) : nullptr;
		return grid && grid->IsAttached() && Scope::SpaceOf(grid) == Scope::SpaceOf(cell) ? grid : nullptr;
	}

	// A follower's capsule can hide the ray at its feet. Probe opposite
	// sides of the footprint. A shallow step may separate those contacts.
	float ExitHeight(RE::TESObjectCELL* cell, const RE::NiPoint3& p)
	{
		auto z = Height(cell, p);
		if (z != Footing::miss) return z;
		for (float radius : {24.f, 32.f, 36.f}) {
			for (auto axis : {RE::NiPoint3{radius, 0.f, 0.f}, RE::NiPoint3{0.f, radius, 0.f}}) {
				auto l = Height(cell, p - axis), r = Height(cell, p + axis);
				if (std::abs(l - p.z) < 14.f && std::abs(r - p.z) < 14.f && std::abs(l - r) < 10.f)
					return (l + r) * .5f;
			}
		}
		return Footing::miss;
	}

	bool HasFloor(RE::TESObjectCELL* cell, const RE::NiPoint3& p)
	{
		cell = FloorCell(cell, p);
		if (!cell) return false;
		const auto z = Height(cell,p);
		if (z != Footing::miss) return z >= p.z - 26.f && z <= p.z + 16.f;
		// A newly arrived companion's capsule can occlude its own landing.
		// Check support on opposing edges of the same footprint. The
		// separate actor occupancy test still excludes unrelated actors.
		for (auto side : {RE::NiPoint3{22.f,0.f,0.f}, RE::NiPoint3{0.f,22.f,0.f}}) {
			auto l=Height(cell,p+side), r=Height(cell,p-side);
			if (std::abs(l-p.z) < 14.f && std::abs(l-r) < 4.f) return true;
		}
		return false;
	}

	// Measure the support on both sides once at handoff. The far side
	// is only drawn in the player's room, so a single ray there misses
	// the street and its steps. Keep no pointers to either physics world.
	Footing TraceFloor(const Portal::Doors::Mapping& map, RE::TESObjectCELL* room,
		RE::FormID linked, RE::NiPoint3 from, RE::NiPoint3 to)
	{
		Footing floor;
		auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(linked);
		auto* street = ref ? ref->GetParentCell() : nullptr;
		if (!street || !room || !room->IsInteriorCell() || !street->IsExteriorCell() ||
		    std::abs(map.toLinked.scale - 1.f) > .001f) return floor;
		const auto offset = to - from;
		const auto distance = std::hypot(offset.x,offset.y);
		const auto inv = map.toLinked.Invert();
		for (int i=0; i<=Footing::last; ++i) {
			const auto point = from + offset * (float(i)/Footing::last);
			const float depth = (point - map.sourceCenter).Dot(map.inward);
			float height = depth < 52.f ? Height(room,point) : Footing::miss;
			if (height == Footing::miss && depth > 0.f) {
				auto other = map.toLinked * point;
				other.z = Height(street,other);
				if (other.z != Footing::miss) height = (inv * other).z;
			}
			floor.height[i] = height != Footing::miss && std::abs(height-point.z)<44.f ? height : Footing::miss;
		}
		// Begin at the last exterior pose. Ease out the capsule's ground
		// clearance over the first half stride instead of dropping it at once.
		float initial = floor.height[0];
		if (initial == Footing::miss && floor.height[1] != Footing::miss)
			initial = floor.height[1];
		if (initial != Footing::miss && std::abs(initial-from.z)<12.f) {
			for (int i=1; i<Footing::last; ++i) {
				const float weight=1.f-(distance*i/Footing::last)/35.f;
				if (weight<=0.f) break;
				if (floor.height[i]!=Footing::miss) floor.height[i]+=(from.z-initial)*weight;
			}
		}
		floor.height[0] = from.z;
		// The capsule can occlude the landing itself. Probe the same
		// landing from the side where necessary, never use an actor as a step.
		if (floor.height[Footing::last] == Footing::miss) {
			const auto side = RE::NiPoint3{-map.inward.y,map.inward.x,0.f} * 26.f;
			auto l=Height(room,to+side), r=Height(room,to-side);
			if (l != Footing::miss && std::abs(l-r) < 4.f && std::abs(l-to.z) < 20.f)
				floor.height[Footing::last] = (l+r)*.5f;
		}
		floor.Fill(distance);
		return floor;
	}

	bool WalkableLanding(RE::TESObjectCELL* cell, const RE::NiPoint3& p)
	{
		auto* mgr = RE::Pathing::GetSingleton();
		RE::BSTSmartPointer<RE::BSPathingCell> path;
		cell = FloorCell(cell, p);
		if (!cell || !mgr ||
		    !mgr->GetPathingCell(p, cell, cell->GetRuntimeData().worldSpace, path) || !path || !path->QLoaded()) return false;
		RE::BSPathingLocation location{p, path};
		RE::FindTriangleForLocationFilterCheckDeltaZ filter;
		filter.maxDistAbove = 24.f;
		filter.maxDistBelow = 24.f;
		if (!location.ResolveToClosestNavmeshAndTriangle(filter) || !location.navMeshInfo ||
		    location.triangle == 0xffff || location.navMeshInfoArray ||
		    location.pathingCell.get() != path.get()) return false;
		auto* mesh = RE::TESForm::LookupByID<RE::NavMesh>(location.navMeshInfo->navMeshID);
		return mesh && mesh->GetSaveParentCell() == cell && location.triangle < mesh->triangles.size() &&
		       location.location.GetDistance(p) < 24.f;
	}

	bool ClearStep(RE::Actor* actor, const RE::NiPoint3& to)
	{
		auto* cell = actor->GetParentCell();
		const auto occupies = [&](RE::Actor* other) {
			if (!other || other == actor || Scope::SpaceOf(other->GetParentCell()) != Scope::SpaceOf(cell) || !other->Get3D()) return false;
			const auto gap = other->GetPosition() - to;
			return Portal::WalkHandoff::LandingOccupied(std::hypot(gap.x, gap.y), std::abs(gap.z));
		};
		auto* list = RE::ProcessLists::GetSingleton();
		if (!list || occupies(RE::PlayerCharacter::GetSingleton())) return false;
		for (const auto h : list->highActorHandles)
			if (occupies(h.get().get())) return false;
		if (cell->IsExteriorCell()) return std::abs(ExitHeight(FloorCell(cell, to), to) - to.z) < 14.f;
		return HasFloor(cell, to);
	}

	bool FinishPoint(Walk& walk, RE::Actor* actor)
	{
		if (walk.projected) {
			if (ClearStep(actor, walk.to) && WalkableLanding(actor->GetParentCell(),walk.to)) return true;
			if (!ClearStep(actor, walk.landing)) return false;
			walk.to = walk.landing;
			return true;
		}
		if ((!walk.tandem && !walk.reserved) || ClearStep(actor, walk.to)) return true;
		if (ClearStep(actor, walk.native)) walk.to = walk.native;
		else if (walk.crossed && ClearStep(actor, walk.last)) walk.to = walk.last;
		else return false;
		return true;
	}

	// The mapped start lies on the far side of the wall, without a floor.
	// Hold it on the first frame as well as the subsequent stride frames.
	void SupportWalk(Walk& walk, RE::Actor* actor)
	{
		auto* controller = actor->GetCharController();
		if (!controller) return;
		if (walk.held != controller) {
			walk.held = controller;
			walk.gravity = controller->gravity;
		}
		Portal::WalkHandoff::Support(*controller, walk.Physical().z);
		RE::hkVector4 velocity;
		controller->GetLinearVelocityImpl(velocity);
		if (velocity.quad.m128_f32[2] < 0.0f) {
			velocity.quad.m128_f32[2] = 0.0f;
			controller->SetLinearVelocityImpl(velocity);
		}
	}

	// A controller can be rebuilt during cell travel. Do not write a saved
	// gravity value into a different controller or put an NPC back on an old path.
	void ReleaseGravity(const Walk& a_walk, RE::Actor* a_actor)
	{
		auto* current = a_actor && a_walk.held ? a_actor->GetCharController() : nullptr;
		Portal::WalkHandoff::Release(current, a_walk.held, a_walk.gravity);
	}

	bool OrdinaryWalk(RE::Actor* actor)
	{
		return actor->IsAIEnabled() && !actor->GetCurrentScene() && !actor->IsInCombat() &&
			!actor->IsInKillMove() && actor->AsActorState()->GetKnockState() == RE::KNOCK_STATE_ENUM::kNormal &&
			actor->AsActorState()->GetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal;
	}

	bool OwnsWalk(const Walk& a_walk, RE::Actor* a_actor, const Passage& current)
	{
		auto* cell = a_actor ? a_actor->GetParentCell() : nullptr;
		if (!Scope::Belongs(a_actor, cell) || !a_actor->Get3D() || a_actor->IsDead() ||
			a_actor->IsInRagdollState() || a_actor->IsOnMount() || !OrdinaryWalk(a_actor) ||
			!a_walk.held || a_actor->GetCharController() != a_walk.held) {
			return false;
		}
		auto* body = a_actor->GetCharController();
		return body->GetHavokWorld() && body->GetHavokWorld() == cell->GetbhkWorld() &&
		       body->gravity == 0.f &&
		       Portal::ActorPolicy::CanContinue(a_walk.passage, current, a_walk.destination,
			       Scope::SpaceOf(cell), a_actor->GetPosition().GetDistance(a_walk.Physical()));
	}

	bool ValidWalk(const Walk& walk, RE::Actor* actor)
	{
		const auto found = std::ranges::find(lastFrameDoors, walk.passage);
		return found != lastFrameDoors.end() && OwnsWalk(walk, actor, *found) &&
		       DoorAccess(*found, true) == Access::Open;
	}

	void StopPacing(RE::Actor* a_actor)
	{
		std::scoped_lock lock(pacedLock);
		std::erase_if(paced, [a_actor](const auto& entry) { return entry.first == a_actor; });
	}

	// Keep physics on the already accepted interior marker until the first
	// follower clears the start. Only the displayed pose stays on the street.
	// Always write an absolute transform, never add an offset every frame.
	bool ShowApproach(RE::Actor* actor, const RE::NiPoint3& position)
	{
		auto* root = actor->Get3D();
		if (!root || !root->parent) return false;
		const auto& parent = root->parent->world;
		if (!(parent.scale > .001f)) return false;
		const auto local = (parent.rotate.Transpose() * (position - parent.translate)) / parent.scale;
		if (!Scope::ValidPosition(local)) return false;
		root->local.translate = local;
		RE::NiUpdateData update;
		root->Update(update);
		return true;
	}

	void EndWalk(Walk& a_walk, RE::Actor* a_actor)
	{
		if (a_actor && a_walk.held && a_walk.held == a_actor->GetCharController()) {
			a_walk.projected = false;
			if (a_actor->Get3D()) a_actor->Update3DPosition(true);
			a_walk.last = a_walk.to;
			SupportWalk(a_walk, a_actor);
		}
		ReleaseGravity(a_walk, a_actor);
		if (a_actor) {
			StopPacing(a_actor);
			a_actor->NotifyAnimationGraph("moveStop");
			// After being held on the walk, the AI left the NPC standing on the marker for one to two
			// seconds (the next one through the door walked into it); with its package evaluated
			// now, it mostly walks on within about 0.1 s.
			a_actor->EvaluatePackage(true, false);
		}
	}

	void CancelWalk(const Walk& a_walk, RE::Actor* a_actor)
	{
		StopPacing(a_actor);
		if ((a_walk.waiting || a_walk.projected) && a_actor && a_actor->Get3D() && a_actor->GetCharController() == a_walk.held &&
		    Scope::SpaceOf(a_actor->GetParentCell()) == a_walk.destination) a_actor->Update3DPosition(true);
		ReleaseGravity(a_walk, a_actor);
		auto* cell = a_actor ? a_actor->GetParentCell() : nullptr;
		if (Scope::Belongs(a_actor, cell) && Scope::SpaceOf(cell) == a_walk.destination &&
			a_actor->Get3D() && !a_actor->IsDead() && !a_actor->IsInRagdollState() && !a_actor->IsOnMount() &&
			OrdinaryWalk(a_actor) && a_walk.held && a_walk.held == a_actor->GetCharController() &&
			a_actor->GetPosition().GetDistance(a_walk.Physical()) < 70.f) {
			a_actor->NotifyAnimationGraph("moveStop");
		}
	}

	// Skyrim already placed this actor on the destination marker before the
	// visual walk started. Only return it there while both ends still exist.
	void SettleWalk(Walk& walk, RE::Actor* actor, const Passage& current)
	{
		if (!OwnsWalk(walk, actor, current) || !Scope::ValidPosition(walk.to) ||
			!Portal::WalkHandoff::CanSettle(walk.passage, current, actor->GetCharController() == walk.held,
				OrdinaryWalk(actor), actor->GetPosition().GetDistance(walk.Physical())) ||
			DoorAccess(current, true) == Access::Invalid) return;
		auto* cell = actor->GetParentCell();
		if (cell->IsExteriorCell() && !Portal::StreetGround::SupportsMarker(cell, walk.to)) return;
		if (!FinishPoint(walk, actor)) return;
		actor->SetPosition(walk.to, true);
		walk.last = walk.to;
		walk.landing = walk.to;
		SupportWalk(walk, actor);
		Portal::Manager::RefreshMergedShapes(walk.door);
	}

	// A load door is activated twice. The teleport fade identifies the chosen
	// source door while the follower is still in the departure world.
	struct Approach
	{
		RE::ActorHandle handle;
		RE::FormID id{};
		Passage pair;
		RE::NiPoint3 from, marker, forward, position;
		Footing floor;
		float finish{}, length{}, progress{}, speed{}, age{}, still{}, retry{};
		float handoff{};
		float deltaLeft{}, deltaRight{}, yaw{};
		bool paused{}, sampled{}, released{}, arrived{}, dog{}, started{}, blocked{}, awaitingFloor{};
		RE::HighProcessData* owner{}; // identity only
		RE::bhkCharacterController* controller{};
	};
	std::vector<Approach> approaching;
	std::unordered_set<const RE::BSGeometry*> approachShapes;
	RE::FormID approachDoor{};
	// The native fade callback and a new AI door request can both activate
	// the same door. Only defer repeats of this exact pending approach.
	std::mutex approachLock;
	std::vector<std::pair<RE::FormID, RE::FormID>> deferred;
	void DeferApproach(RE::FormID actor, RE::FormID door, bool start)
	{
		std::scoped_lock lock(approachLock);
		if (!start)
			std::erase(deferred, std::pair{actor, door});
		else if (std::ranges::find(deferred, std::pair{actor, door}) == deferred.end())
			deferred.emplace_back(actor, door);
	}
	void ClearDeferred()
	{
		std::scoped_lock lock(approachLock);
		deferred.clear();
	}

	bool Following(RE::Actor* a)
	{
		if (!a || !a->IsPlayerTeammate() || !Scope::Belongs(a, a->GetParentCell()) || !OrdinaryWalk(a) || !a->Get3D() ||
			a->IsDead() || a->IsOnMount() || a->IsInRagdollState())
			return false;
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* process = a->GetActorRuntimeData().currentProcess;
		auto* body = a->GetCharController();
		if (!player || player->HasActorDoingCommand() || !body || !body->GetHavokWorld() ||
			body->GetHavokWorld() != a->GetParentCell()->GetbhkWorld() || !process || !process->high || !process->middleHigh ||
			process->IsInCommandState() || !(body->gravity > 0.f))
			return false;
		auto& base = process->currentPackage;
		auto* once = process->middleHigh->runOncePackage.package;
		return base.package &&
			   (base.package->GetFormID() == 0x5c84b || base.package->packData.packType.get() == RE::PACKAGE_TYPE::kFollow) &&
			   base.target.get().get() == player &&
			   (!once || (once->IsDynamicForm() && once->packData.packType.get() == RE::PACKAGE_TYPE::kMovementBlocked)) &&
			   a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kWaitingForPlayer) == 0.f;
	}

	bool FadingAt(RE::Actor* actor, const Passage& pair)
	{
		auto* high = actor->GetHighProcess();
		if (!high || high->fadeState != RE::HighProcessData::FADE_STATE::kTeleportOut || !high->fadeTrigger) return false;
		return high->fadeTrigger == RE::TESForm::LookupByID<RE::TESObjectREFR>(pair.linked);
	}

	void ReleaseApproach(Approach& walk, RE::Actor* actor, bool resume = true)
	{
		DeferApproach(walk.id, walk.pair.linked, false);
		StopPacing(actor);
		if (walk.started && actor && actor->Get3D() && Following(actor) && actor->GetHighProcess() == walk.owner &&
			actor->GetCharController() == walk.controller)
		{
			if (!actor->IsMoving()) actor->NotifyAnimationGraph("moveStop");
			// Only resume the AI after the landing has been reached on a supported floor.
			// On exit the high process can still point at the shop. Evaluating
			// now drops MovementBlocked, then steers back through the door
			// using street coordinates in that shop. ArrivalPath must go first.
			if (resume && walk.pair.here.room && walk.arrived && walk.progress >= walk.length && Scope::SpaceOf(actor->GetParentCell()) == walk.pair.here &&
				WalkableLanding(actor->GetParentCell(), actor->GetPosition()))
				actor->EvaluatePackage(true, false);
		}
	}

	// The shop floor ends before the exterior teleport marker. Find a
	// supported overlap first, then walk the remaining steps in the street
	// world. Without a walkable overlap leave the transfer to Skyrim.
	bool TraceExit(Approach& walk, const Portal::Doors::Mapping& map, RE::TESObjectCELL* shop,
	    RE::TESObjectCELL* street, const RE::NiPoint3& start, const RE::NiPoint3& marker, float run)
	{
		if (!shop || !shop->IsInteriorCell() || std::abs(map.toLinked.scale - 1.f) > .001f) return false;
		const auto inverse = map.toLinked.Invert();
		const auto axis = marker - start;
		const auto indoors = [&](const RE::NiPoint3& p) {
			auto q = map.toLinked * p;
			q.z = ExitHeight(shop, q);
			return q.z == Footing::miss ? Footing::miss : (inverse * q).z;
		};
		const float slope = -axis.Dot(map.inward);
		const float depth = (start - map.sourceCenter).Dot(map.inward);
		if (slope <= depth) return false;
		for (float beyond : {40.f, 36.f, 44.f, 32.f, 48.f, 24.f, 16.f}) {
			float f = (depth + beyond) / slope;
			if (f >= 1.f) continue;
			auto q = start + axis * f;
			auto z = indoors(q);
			q.z = ExitHeight(FloorCell(street, q), q);
			if (z == Footing::miss || q.z == Footing::miss || std::abs(z - q.z) > 12.f ||
			    q.GetDistance(marker) > 95.f || !WalkableLanding(street, q)) continue;
			walk.handoff = f * run;
			break;
		}
		if (walk.handoff <= 0.f) return false;
		auto& floor = walk.floor;
		floor.height[0] = start.z;
		for (int i=1; i<=Footing::last; ++i) {
			const float f = float(i) / Footing::last;
			const auto p = start + axis * f;
			const float z = f * run < walk.handoff ? indoors(p) : ExitHeight(FloorCell(street, p), p);
			floor.height[i] = std::abs(z - p.z) < 36.f ? z : Footing::miss;
		}
		if (floor.height[Footing::last] == Footing::miss && HasFloor(street, marker))
			floor.height[Footing::last] = marker.z;
		return floor.Fill(run);
	}

	bool StartApproach(RE::Actor* actor, const Passage& pair, const Portal::Doors::Mapping& map, Approach& walk)
	{
		auto* room = RE::PlayerCharacter::GetSingleton()->GetParentCell();
		auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(pair.linked);
		auto* extra = door ? door->extraList.GetByType<RE::ExtraTeleport>() : nullptr;
		if (!extra || !extra->teleportData) return false;
		const auto marker = extra->teleportData->position;
		if (!Scope::ValidPosition(marker)) return false;
		const auto start = map.toLinked.Invert() * actor->GetPosition();
		const auto offset = start - map.sourceCenter;
		const auto depth = offset.Dot(map.inward);
		const auto side = std::abs(offset.x * map.inward.y - offset.y * map.inward.x);
		auto axis = marker - start;
		axis.z = 0.f;
		float run = std::hypot(axis.x, axis.y);
		if (!(depth > 0 && depth < 400.f && run > depth && run < 475.f && side <= map.halfWidth &&
			  std::abs(start.z - marker.z) < 80.f && WalkableLanding(room, marker)))
			return false;
		if (pair.here.world) {
			if (!TraceExit(walk, map, actor->GetParentCell(), room, start, marker, run)) return false;
		} else {
			walk.handoff = run;
			walk.floor = TraceFloor(map, room, pair.linked, start, marker);
			if (!walk.floor.ready) return false;
		}
		auto* model = actor->Get3D();
		const bool dog = model->GetObjectByName("Canine_LFrontLegToe") && model->GetObjectByName("Canine_RFrontLegToe");
		if (!dog && (!model->GetObjectByName("NPC L Foot [Lft ]") || !model->GetObjectByName("NPC R Foot [Rft ]"))) return false;
		walk.handle = actor->GetHandle();
		walk.owner = actor->GetHighProcess();
		walk.controller = actor->GetCharController();
		walk.id = actor->GetFormID();
		DeferApproach(walk.id, pair.linked, true);
		walk.pair = pair;
		walk.from = walk.position = start;
		walk.marker = marker;
		walk.forward = axis / run;
		walk.finish = walk.length = run;
		// Walk off the landing for a second companion, only while the
		// next span stays on the destination floor and clear of the player.
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (std::ranges::any_of(RE::ProcessLists::GetSingleton()->highActorHandles, [&](const RE::ActorHandle& h) {
				auto next = h.get();
				return next && next.get() != actor && next->IsPlayerTeammate() &&
					   std::ranges::find(approaching, h, &Approach::handle) == approaching.end() &&
					   Scope::SpaceOf(next->GetParentCell()) == pair.there &&
					   (next->GetPosition().GetDistance(actor->GetPosition()) < 400.f ||
					    (pair.here.world && Following(next.get())));
			}))
		{
			for (float reach = 16.f; reach <= 96.f; reach += 16.f)
			{
				auto target = marker + walk.forward * reach;
				if (target.GetDistance(player->GetPosition()) <= 86.f || !WalkableLanding(room, target) || !HasFloor(room, target) ||
					std::ranges::any_of(RE::ProcessLists::GetSingleton()->highActorHandles, [&](auto h) {
						auto other = h.get();
						return other && Scope::SpaceOf(other->GetParentCell()) == pair.here && other->GetPosition().GetDistance(target) < 64.f;
					}))
					break;
				walk.finish = run + reach;
			}
		}
		walk.dog = dog;
		walk.yaw = actor->GetAngleZ() - map.yawDelta;
		walk.speed = actor->GetWalkSpeed();
		if (!(walk.speed > 1.f && walk.speed < 400.f)) walk.speed = kWalkSpeed;
		return true;
	}

	// An animated foot moving backward relative to the body carries the
	// body forward. Never advance a planted pose using elapsed time alone.
	float FootStep(Approach& a, RE::Actor* actor, const RE::NiPoint3& forward, float dt)
	{
		auto* root = actor->Get3D();
		auto* l = root->GetObjectByName(a.dog ? "Canine_LFrontLegToe" : "NPC L Foot [Lft ]");
		auto* r = root->GetObjectByName(a.dog ? "Canine_RFrontLegToe" : "NPC R Foot [Rft ]");
		if (!l || !r) return 0.f;
		const auto left = (l->world.translate - root->world.translate).Dot(forward);
		const auto right = (r->world.translate - root->world.translate).Dot(forward);
		float step = a.sampled ? std::max(a.deltaLeft - left, a.deltaRight - right) : 0.f;
		a.deltaLeft = left;
		a.deltaRight = right;
		a.sampled = true;
		return step > .15f ? std::min(step, dt * a.speed * 1.65f) : 0.f;
	}

	// Physical support is checked in the world still owning the actor.
	// A controller may block the center ray. Require both edges in that case.
	bool StreetSupport(RE::TESObjectCELL* street, const RE::NiPoint3& target)
	{
		if (!street || !street->IsExteriorCell()) return false;
		auto z = Height(street, target);
		if (z != Footing::miss) return std::abs(z - target.z) < 18.f;
		for (auto axis : {RE::NiPoint3{1.f, 0, 0}, RE::NiPoint3{0, 1.f, 0}})
		{
			for (float reach : {24.f, 36.f})
			{
				auto left = Height(street, target + axis * reach);
				auto right = Height(street, target - axis * reach);
				if (std::abs(left - target.z) < 18.f && std::abs(right - target.z) < 18.f) return true;
			}
		}
		return false;
	}

	// At an exterior cell boundary Skyrim can keep the first threshold
	// triangle as the follow goal after the player has already walked into
	// the adjoining cell. Wait for a real, walkable position on the door's
	// landing grid before replanning. Never activate a door for an actor.
	struct PartyExit
	{
		RE::FormID source{}, destination{};
		std::uint32_t generation{};
		float age{};
		std::vector<RE::ActorHandle> routes;
	};
	PartyExit partyExit;

	template <class Sides> void GuideParty(const Sides& sides, float dt)
	{
		auto& exit = partyExit;
		if (!exit.source) return;
		exit.age += dt;
		const auto side = std::ranges::find_if(sides, [&](auto& s) {
			return s.passage.door == exit.destination && s.passage.linked == exit.source &&
			       s.passage.here.world && s.passage.there.room;
		});
		if (exit.age > 4.f || side == sides.end() || !side->passable ||
		    (exit.generation && exit.generation != side->passage.generation) ||
		    DoorAccess(side->passage, true) != Access::Open) {
			exit = {};
			return;
		}
		const auto pair = side->passage;
		exit.generation = pair.generation;
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* high = player->GetHighProcess();
		auto* cell = player->GetParentCell();
		auto* mgr = RE::Pathing::GetSingleton();
		auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(pair.linked);
		auto* extra = door ? door->extraList.GetByType<RE::ExtraTeleport>() : nullptr;
		if (!mgr || !high || !extra || !extra->teleportData || player->GetPlayerRuntimeData().queuedTargetLoc.isValid ||
		    player->IsOnMount() || !cell || !cell->IsExteriorCell()) { exit = {}; return; }
		auto at = player->GetPosition();
		auto marker = extra->teleportData->position;
		if (!Scope::ValidPosition(marker) || !Scope::ValidPosition(at) || at.GetDistance(marker) > 650.f ||
		    high->unk1B8 || !high->unk1B0 || !high->unk1C0 || !Scope::ValidPosition(high->unk1A0)) return;
		auto* start = FloorCell(cell, high->unk1A0);
		if (!start || start == cell || !start->IsAttached() || FloorCell(cell, at)!=cell ||
		    FloorCell(cell, marker)!=cell || high->unk1A0.GetDistance(side->mapping.sourceCenter) > 192.f) return;
		auto* world = cell->GetRuntimeData().worldSpace;
		RE::BSTSmartPointer<RE::BSPathingCell> before, path;
		if (!world || world != start->GetRuntimeData().worldSpace ||
		    !mgr->GetPathingCell(high->unk1A0, start, world, before) || !before || !before->QLoaded() ||
		    !mgr->GetPathingCell(at, cell, world, path) || !path || !path->QLoaded()) return;
		RE::BSPathingLocation loc{ at, path };
		RE::FindTriangleForLocationFilterCheckDeltaZ floor;
		floor.maxDistAbove = floor.maxDistBelow = 32.f;
		if (!loc.ResolveToClosestNavmeshAndTriangle(floor) || !loc.navMeshInfo || loc.navMeshInfoArray ||
		    loc.pathingCell.get()!=path.get() || loc.triangle==0xffff || loc.location.GetDistance(at)>32.f) return;
		auto* mesh = RE::TESForm::LookupByID<RE::NavMesh>(loc.navMeshInfo->navMeshID);
		if (!mesh || mesh->GetSaveParentCell()!=cell || loc.triangle >= mesh->triangles.size()) return;
		static_assert(offsetof(RE::HighProcessData, unk1C8) - offsetof(RE::HighProcessData, unk1A0) ==
		              offsetof(RE::BSPathingLocation, triangle));
		auto& cache = *reinterpret_cast<RE::BSPathingLocation*>(std::addressof(high->unk1A0));
		logger::info("portal: updating follower destination {:08X} -> {:08X} goal {:08X}/{} old {} flags {} age {:.2f}",
		    start->GetFormID(),cell->GetFormID(),mesh->GetFormID(),loc.triangle,cache.pathingCell.get()==before.get(),cache.flags,exit.age);
		// The engine marks this cached target with the low bit set even
		// with a resolved triangle. Require a matching independent resolve.
		RE::BSPathingLocation prior{cache.location,before};
		if (cache.pathingCell.get()!=before.get() || (cache.flags & ~1u) || cache.triangle==0xffff ||
		    !prior.ResolveToClosestNavmeshAndTriangle(floor) || prior.navMeshInfoArray ||
		    prior.navMeshInfo != cache.navMeshInfo || prior.triangle != cache.triangle ||
		    prior.pathingCell.get() != before.get() ||
		    player->GetParentCell()!=cell || player->GetPosition().GetDistance(at)>1.f) {exit = {};return;}
		const auto needsRoute = [&](RE::Actor* actor) {
			return Following(actor) && Scope::SpaceOf(actor->GetParentCell()) == pair.there &&
			    !actor->GetActorRuntimeData().currentProcess->middleHigh->runOncePackage.package &&
			    actor->GetHighProcess()->fadeState == RE::HighProcessData::FADE_STATE::kNormal;
		};
		if (!std::ranges::any_of(exit.routes,[&](auto h){return needsRoute(h.get().get());})) return;
		cache.location = at;
		cache.pathingCell = path;
		cache.navMeshInfo = loc.navMeshInfo;
		cache.triangle = loc.triangle;
		auto routes = std::move(exit.routes);
		exit = {};
		for (auto h : routes) {
			auto actor = h.get();
			if (DoorAccess(pair, true) != Access::Open) break;
			if (!needsRoute(actor.get())) continue;
			actor->GetActorRuntimeData().currentProcess->middleHigh->forceNextUpdate = true;
			logger::info("portal: refreshing follower route {:08X} old path {}",actor->GetFormID(),actor->IsPathing());
			actor->EvaluatePackage(true, true);
		}
	}

	template <class Sides> void ApproachDoors(const Sides& sides, float dt)
	{

		if (!(dt > 0.f)) return;
		dt = std::min(dt, .10f);
		GuideParty(sides,dt);
		auto* lists = RE::ProcessLists::GetSingleton();
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* room = player->GetParentCell();
		const auto& high = lists->highActorHandles;
		const std::vector<RE::ActorHandle> handles(high.begin(), high.end());
		for (auto h : handles)
		{
			auto actor = h.get();
			if (!Following(actor.get()) || std::ranges::find(approaching, h, &Approach::handle) != approaching.end()) continue;
			for (auto& side : sides)
			{
				auto& pair = side.passage;
				if (!((pair.here.room && pair.there.world) || (pair.here.world && pair.there.room)) ||
					Scope::SpaceOf(actor->GetParentCell()) != pair.there ||
					!FadingAt(actor.get(), pair))
					continue;
				Approach a{};
				if (StartApproach(actor.get(), pair, side.mapping, a)) {
					approaching.push_back(a);
				} else if (pair.here.world && std::ranges::any_of(approaching, [&](const Approach& lead) {
					return lead.pair == pair && !lead.awaitingFloor &&
					    lead.position.GetDistance(lead.marker) < 120.f &&
					    (lead.arrived || lead.released);
				})) {
					// A capsule on the landing can obscure the floor probes.
					// Do not let the engine finish a second fade onto the same
					// marker while its previous owner is still walking off it.
					Approach wait{};
					wait.pair = pair;
					wait.handle = h;
					wait.owner = actor->GetHighProcess();
					wait.controller = actor->GetCharController();
					wait.id = actor->GetFormID();
					wait.position = side.mapping.toLinked.Invert() * actor->GetPosition();
					wait.awaitingFloor = wait.paused = true;
					DeferApproach(wait.id, pair.linked, true);
					approaching.push_back(wait);
					logger::info("portal: companion {:08X} waiting for shared landing {:08X}", wait.id, pair.linked);
				}
				break;
			}
		}
		std::erase_if(approaching, [&](Approach& a) {
			auto holder = a.handle.get();
			auto* actor = holder.get();
			auto side = std::ranges::find_if(sides, [&](auto& s) { return s.passage == a.pair; });
			auto finish = [&]() {
				ReleaseApproach(a, actor);
				return true;
			};
			if (!Following(actor) || side == sides.end() || DoorAccess(a.pair, side->passable) == Access::Invalid)
				return finish();
			auto& map = side->mapping;
			auto space = Scope::SpaceOf(actor->GetParentCell());
			auto* high = actor->GetHighProcess();
			if (!high || high != a.owner || (!a.arrived && space == a.pair.there && actor->GetCharController() != a.controller))
				return finish();
			if (a.awaitingFloor) {
				if (space != a.pair.there || !FadingAt(actor, a.pair)) return finish();
				Approach ready{};
				if (StartApproach(actor, a.pair, map, ready)) {
					a = ready;
				} else {
					a.age += dt;
					if (a.age >= 3.f || !std::ranges::any_of(approaching, [&](const Approach& lead) {
							return lead.pair == a.pair && !lead.awaitingFloor && lead.handle != a.handle &&
							    (lead.arrived || lead.released) && lead.position.GetDistance(lead.marker) < 120.f;
						})) return finish();
					high->fadeAlpha = 1.f;
					KeepVisible(actor);
					return false;
				}
			}
			// The engine can complete a fade requested before a lock even
			// while both ends are locked. Hold on the departure side. An actor
			// already on the other side can still walk clear of the landing.
			if (!a.arrived && space == a.pair.there && !a.released && FadingAt(actor, a.pair))
			{
				if (!side->passable || DoorAccess(a.pair, true) != Access::Open)
				{
					if (!a.paused && a.started) actor->NotifyAnimationGraph("moveStop");
					a.paused = true;
					a.started = a.sampled = false;
					a.still = a.retry = 0;
					high->fadeAlpha = 1.f;
					KeepVisible(actor);
					return false;
				}
				if (a.paused)
				{
					// Restart from the actual feet if native pathing moved
					// them while the lock was held. Never snap back.
					const auto current = map.toLinked.Invert() * actor->GetPosition();
					if (current.GetDistance(a.position) > 1.f)
					{
						Approach resumed{};
						if (!StartApproach(actor, a.pair, map, resumed)) return finish();
						a = resumed;
					}
					a.paused = false;
				}
			}
			a.age += dt;
			if (!(a.age < (a.pair.here.world ? 11.f : 7.f))) return finish();
			const bool arrived = space == a.pair.here && !a.arrived;
			if (arrived)
			{
				if (!a.released || actor->GetPosition().GetDistance(a.marker) > 24.f) return finish();
				a.arrived = true;
				a.controller = actor->GetCharController();
				if (!ClearStep(actor, a.position) || !WalkableLanding(room, a.position)) return finish();
				a.sampled = false;
				KeepVisible(actor);
				Portal::Manager::RefreshMergedShapes(a.pair.door);
			} else if (space != (a.arrived ? a.pair.here : a.pair.there) || (!a.arrived && !FadingAt(actor, a.pair)))
				return finish();
			// No further departure-side writes after releasing the transfer.
			if (a.released && !a.arrived) return false;
			if (actor->GetCharController() != a.controller) return finish();
			auto dir = a.arrived ? a.forward : map.toLinked.rotate * a.forward;
			const float turn = std::remainder(std::atan2(a.forward.x, a.forward.y) - a.yaw, 6.2831853f);
			const float rate = dt * 5.5f;
			a.yaw += std::clamp(turn, -rate, rate);
			const float heading = a.arrived ? a.yaw : a.yaw + map.yawDelta;
			auto position = a.arrived ? actor->GetPosition() : map.toLinked.Invert() * actor->GetPosition();
			if (!arrived && position.GetDistance(a.position) > 64.f) return finish();
			float step = FootStep(a, actor, dir, dt);
			if (std::abs(turn) > .5f) step = 0.f;
			float clearance = (a.arrived ? a.finish : a.handoff) - a.progress;
			for (const auto& other : approaching)
			{
				if (&a == &other || other.handle == a.handle || other.pair != a.pair) continue;
				float ahead = (other.position - a.position).Dot(a.forward);
				if (ahead > 0.f && ahead < clearance + 64.f) clearance = std::max(0.f, ahead - 64.f);
			}
			// An occupied landing is a queue, not a stalled gait.
			if (!a.arrived && a.pair.here.world && clearance <= 0.f) {
				if (a.started) actor->NotifyAnimationGraph("moveStop");
				a.started = a.sampled = false;
				a.still = a.retry = 0.f;
				high->fadeAlpha = 1.f;
				KeepVisible(actor);
				return false;
			}
			a.retry += dt;
			a.still = step < .22f * dt * a.speed ? a.still + dt : 0.f;
			// The door request can change a following actor into MovementBlocked
			// while already in stride. Restart locomotion on the transition.
			auto* once = actor->GetActorRuntimeData().currentProcess->middleHigh->runOncePackage.package;
			const bool stopped = once && once->packData.packType.get() == RE::PACKAGE_TYPE::kMovementBlocked;
			const bool interrupted = stopped && !a.blocked;
			a.blocked = stopped;
			if (clearance > 0 && (!a.started || interrupted || (a.still > .12f && a.retry > .20f)))
			{
				a.started = true;
				a.retry = 0;
				if (a.dog && (interrupted || a.still > .12f))
				{
					actor->GetActorRuntimeData().currentProcess->StopCurrentIdle(actor, false);
					actor->NotifyAnimationGraph("IdleStop");
				}
				actor->NotifyAnimationGraph("moveStart");
			}
			if (a.still > 1.f) return finish();
			auto next = std::min(a.arrived ? a.finish : a.handoff, a.progress + std::min(step, clearance));
			auto target = a.from + a.forward * next;
			target.z = a.floor.At(next);
			if (a.arrived)
			{
				if (next > a.length) {
					if (a.pair.here.world) {
						target.z = a.position.z;
						auto z = ExitHeight(FloorCell(room, target), target);
						if (!(std::abs(z - a.position.z) < 12.f)) return finish();
						target.z = z;
					} else {
						auto z = Height(room, target);
						if (std::abs(z - target.z) < 12.f) target.z = z;
					}
				}
				if (!ClearStep(actor, target)) return finish();
			}
			if (!a.arrived)
			{
				// Hand over on a supported point shared by the two floors.
				const auto available = [&](const RE::NiPoint3& q) {
					return (a.pair.here.world ? std::abs(ExitHeight(FloorCell(room, q), q) - q.z) < 14.f :
					        HasFloor(room, q)) && player->GetPosition().GetDistance(q) > 72.f &&
						   std::ranges::none_of(handles, [&](RE::ActorHandle h) {
							   auto other = h.get();
							   return other && other.get() != actor && Scope::SpaceOf(other->GetParentCell()) == a.pair.here &&
									  other->GetPosition().GetDistance(q) < 64.f;
						   });
				};
				const bool exiting = a.pair.here.world != 0;
				const auto local = map.toLinked * target;
				const bool supported = exiting ? std::abs(ExitHeight(actor->GetParentCell(), local) - local.z) < 14.f :
				    StreetSupport(actor->GetParentCell(), map.toLinked * target);
				const bool atLanding = exiting ? next >= a.handoff : (target - a.marker).SqrLength() < 32.f * 32.f;
				if (!supported || (atLanding && (!available(target) || !available(a.marker) ||
				    (exiting && !WalkableLanding(room, a.marker)))))
				{
					if (exiting) {
						high->fadeAlpha = 1.f;
						KeepVisible(actor);
						return false;
					}
					next = a.progress;
					target = a.position;
				} else if ((target - map.sourceCenter).Dot(map.inward) < 0.f && atLanding &&
						   WalkableLanding(room, target))
				{
					a.released = true;
				}
				high->fadeAlpha = 1.f;
				KeepVisible(actor);
			}
			a.position = target;
			a.progress = next;
			auto real = a.arrived ? target : map.toLinked * target;
			actor->SetHeading(heading);
			actor->SetPosition(real, true);
			actor->Update3DPosition(true);
			if (a.released && !a.arrived)
			{
				logger::info("portal: companion {:08X} reached {:08X}, {:.1f} units from landing", a.id,
				    a.pair.linked, a.position.GetDistance(a.marker));
				high->fadeAlpha = .01f;
				DeferApproach(a.id, a.pair.linked, false);
			}
			if (a.arrived && a.progress >= a.finish) return finish();
			return false;
		});
		for (auto& a : approaching) {
			if (a.paused) continue;
			if (auto actor = a.handle.get()) {
				std::scoped_lock lock(pacedLock);
				paced.emplace_back(actor.get(), a.speed);
			}
		}
	}

	void UpdateWalks(float a_delta)
	{
		// Use the preceding frame's visual positions for pacing. A leader's
		// controller may already be at the other end of the corridor.
		std::vector<std::pair<RE::ActorHandle,RE::NiPoint3>> visible;
		if (walks.size() > 1) {
			for (const auto& walk : walks) visible.emplace_back(walk.actor,walk.last);
		}
		const auto aheadPosition = [&](RE::Actor* other) {
			for (const auto& [handle, p] : visible)
				if (handle.get().get() == other) return p;
			return other->GetPosition();
		};
		std::erase_if(walks, [a_delta,&aheadPosition](Walk& a_walk) {
			auto actor = a_walk.actor.get();
			if (!ValidWalk(a_walk, actor.get())) {
				// A lock can change even between scanning the open doors and
				// advancing this actor. Finish only its proven native landing.
				if (DoorAccess(a_walk.passage, true) == Access::Closed)
					SettleWalk(a_walk, actor.get(), a_walk.passage);
				CancelWalk(a_walk, actor.get());
				if (actor) {
					keptVisible.erase(actor->GetFormID());
				}
				Portal::Manager::RefreshMergedShapes(a_walk.door);
				return true;
			}
			KeepVisible(actor.get());
			const auto path = a_walk.to - a_walk.from;
			const float distance = std::max(a_walk.floor.ready ? std::hypot(path.x,path.y) : path.Length(), 1.0f);
			if (a_walk.waiting) {
				using namespace Portal::WalkHandoff;
				a_walk.waited += std::max(0.f, a_delta);
				auto first = a_walk.ahead.get();
				const bool same = first && first->GetParentCell() == actor->GetParentCell() &&
				                  !first->IsDead() && first->Get3D() && first->IsPlayerTeammate() &&
				                  actor->IsPlayerTeammate() && OrdinaryWalk(first.get());
				const auto diff = same ? aheadPosition(first.get()) - a_walk.from : RE::NiPoint3{};
				const float gap = (diff.x * path.x + diff.y * path.y) / distance;
				// Recheck the actual start against other actors just before
				// moving the controller. The exterior floor was sampled in its
				// own world, so an interior ground ray here would miss.
				bool space = true;
				if (same && gap >= 60.f) {
					auto occupied = [&](RE::Actor* other) {
						if (!other || other == actor.get() || other->GetParentCell() != actor->GetParentCell() || !other->Get3D()) return false;
						const auto d = other->GetPosition() - a_walk.from;
						return LandingOccupied(std::hypot(d.x,d.y), std::abs(d.z));
					};
					auto* lists = RE::ProcessLists::GetSingleton();
					space = lists && !occupied(RE::PlayerCharacter::GetSingleton()) &&
					        std::ranges::none_of(lists->highActorHandles, [&](const RE::ActorHandle& h) { return occupied(h.get().get()); });
				}
				const auto next = SpaceAhead(gap, a_walk.waited, same, space);
				if (next == QueueStep::Start) {
					a_walk.waiting = false;
					a_walk.last = a_walk.from;
					actor->SetHeading(a_walk.heading);
					if (a_walk.projected) ShowApproach(actor.get(), a_walk.last);
					else {
						actor->SetPosition(a_walk.last, true);
						actor->Update3DPosition(true);
					}
					SupportWalk(a_walk, actor.get());
					actor->NotifyAnimationGraph("moveStart");
					logger::info("portal: follower {:08X} started after {:.2f}s gap={:.1f}", actor->GetFormID(), a_walk.waited, gap);
					return false;
				}
				if (next == QueueStep::Hold && ShowApproach(actor.get(), a_walk.from)) {
					SupportWalk(a_walk, actor.get());
					return false;
				}
				CancelWalk(a_walk, actor.get());
				Portal::Manager::RefreshMergedShapes(a_walk.door);
				return true;
			}
			// Read this frame's pose only. A cell transfer can replace the
			// skeleton, so don't retain bone pointers between frames.
			auto* root = actor->Get3D();
			auto* left = root->GetObjectByName("NPC L Foot [Lft ]");
			auto* right = root->GetObjectByName("NPC R Foot [Rft ]");
			if (a_walk.canine) {
				left = root->GetObjectByName("Canine_LFrontLegToe");
				right = root->GetObjectByName("Canine_RFrontLegToe");
			}
			const auto span = left && right ? left->world.translate - right->world.translate : RE::NiPoint3{};
			const float lead = (span.x * path.x + span.y * path.y) / distance;
			// The leader may plant both feet to draw a weapon once in the
			// room. Never tow that stance toward a discretionary extension.
			const bool onLanding = a_walk.reserved && a_walk.crossed && !a_walk.canine &&
			                       left && right && std::isfinite(lead) && !actor->IsMoving() &&
			                       (a_walk.last - a_walk.native).Dot(path) >= 0.f;
			if (a_walk.stance.Planted(onLanding, lead, a_delta) && ClearStep(actor.get(), a_walk.last) &&
			    (!a_walk.projected || WalkableLanding(actor->GetParentCell(),a_walk.last))) {
				a_walk.to = a_walk.last;
				actor->SetPosition(a_walk.to, true);
				actor->Update3DPosition(true);
				EndWalk(a_walk, actor.get());
				Portal::Manager::RefreshMergedShapes(a_walk.door);
				return true;
			}
			bool resume = a_walk.stride.Tick(a_delta, actor->IsMoving(), lead, !a_walk.canine && left && right && std::isfinite(lead));
			if (a_walk.canine) {
				auto* bl = root->GetObjectByName("Canine_LBackLegToe");
				auto* br = root->GetObjectByName("Canine_RBackLegToe");
				bool sitting=false, lying=false;
				actor->GetGraphVariableBool("isIdleSitting", sitting);
				actor->GetGraphVariableBool("isIdleLay", lying);
				const auto back = bl && br ? bl->world.translate - br->world.translate : RE::NiPoint3{};
				const float rear = (back.x * path.x + back.y * path.y) / distance;
				resume = a_walk.paws.Tick(a_delta,lead,rear,sitting || lying || !left || !right || !bl || !br);
				if (resume) actor->NotifyAnimationGraph("IdleStop");
			}
			const float requested = a_walk.stride.Distance(a_walk.speed, a_walk.fromRest);
			float step = std::max(0.f, requested - a_walk.strideAt);
			a_walk.strideAt = requested;
			if (auto leader = a_walk.ahead.get(); leader && leader->GetParentCell() == actor->GetParentCell()) {
				const auto offset = aheadPosition(leader.get()) - a_walk.last;
				const float along = offset.Dot(path) / distance;
				const float side = (offset.x * path.y - offset.y * path.x) / distance;
				if (along > 0.f && std::abs(side) < 56.f && std::abs(offset.z) < 80.f)
					step = Portal::WalkHandoff::Advance(step, along);
			}
			if (a_walk.canine && a_walk.paws.held) step = 0.f;
			a_walk.covered += step;
			const float done = a_walk.covered / distance;
			if (a_walk.tandem || a_walk.canine || a_walk.reserved) {
				a_walk.stopped = step < .01f && !a_walk.paws.held ? a_walk.stopped + a_delta : 0.f;
				if (a_walk.paws.hold >= 1.4f) a_walk.stopped = 1.f;
				if (a_walk.stopped > .8f || done >= 1.f) {
					if (!FinishPoint(a_walk, actor.get())) {
						CancelWalk(a_walk, actor.get());
						Portal::Manager::RefreshMergedShapes(a_walk.door);
						return true;
					}
				}
			}
			if (done >= 1.0f || a_walk.stopped > .8f) {
				Portal::Manager::RefreshMergedShapes(a_walk.door);
				actor->SetPosition(a_walk.to, true);
				EndWalk(a_walk, actor.get());
				return true;
			}
			if (resume) {
				actor->NotifyAnimationGraph("moveStart");
			}
			if (!a_walk.crossed && done >= a_walk.crossAt) {
				a_walk.crossed = true;
				Portal::Manager::RefreshMergedShapes(a_walk.door);
			}
			a_walk.last = a_walk.from + path * done;
			if (a_walk.floor.ready) a_walk.last.z = a_walk.floor.At(done * std::hypot(path.x,path.y));
			actor->SetHeading(a_walk.heading);
			if (a_walk.projected) {
				// Keep the supported landing during a stride. A moving AI
				// must not drift back onto the next arrival's capsule.
				if (actor->GetPosition().GetDistance(a_walk.landing) > 2.f &&
				    ClearStep(actor.get(), a_walk.landing))
					actor->SetPosition(a_walk.landing, true);
				if (!ShowApproach(actor.get(), a_walk.last)) {
					CancelWalk(a_walk, actor.get());
					Portal::Manager::RefreshMergedShapes(a_walk.door);
					return true;
				}
			} else {
				actor->SetPosition(a_walk.last, true);
				if (a_walk.floor.ready) actor->Update3DPosition(true);
			}
			SupportWalk(a_walk, actor.get());
			return false;
		});
		WatchArrivals();
		std::scoped_lock lock(pacedLock);
		paced.clear();
		for (auto& walk : walks) {
			if (auto actor = walk.actor.get()) {
				paced.emplace_back(actor.get(), walk.waiting || walk.stopped > .05f ? 0.f : walk.speed);
			}
		}
	}
}

namespace Portal::NpcTravel
{
	bool StreetWalk(RE::Actor* actor, RE::NiPoint3& landing)
	{
		for (const auto& a : approaching) {
			if (a.pair.here.world && a.arrived && a.handle.get().get() == actor) {
				landing = a.marker;
				return true;
			}
		}
		return false;
	}

	bool UsingEntrance(const Manager::Active& pair)
	{
		// The actor still needs the same transform for the step off the threshold.
		return std::ranges::any_of(approaching, [&](const Approach& walk) {
			return walk.pair.door == pair.sourceDoor && walk.pair.linked == pair.linkedDoor &&
			    walk.pair.generation == pair.generation && walk.handle.get();
		});
	}

	bool PendingApproach(RE::TESObjectREFR* actor, RE::TESObjectREFR* door)
	{
		if (!actor || !door) return false;
		const auto pair = std::pair{actor->GetFormID(), door->GetFormID()};
		std::scoped_lock lock(approachLock);
		return std::ranges::find(deferred, pair) != deferred.end();
	}

	void Install()
	{
		REL::Relocation<std::uintptr_t> speedChannel{ RE::VTABLE_BSTAnimationGraphDataChannel_Actor_float_ActorSpeedChannel_[0] };
		SpeedChannelHook::func = speedChannel.write_vfunc(0x1, SpeedChannelHook::Thunk);
		// MovementMessageActivateDoor's handler, its call that starts the activate idle at the door.
		REL::Relocation<std::uintptr_t> site{ REL::RelocationID(36854, 37878), REL::Relocate(0x1A3, 0x1AA) };
		Hooks::RequireCall(site.address(), REL::RelocationID(38289, 39255), "npc travel: door idle");
		DoorIdleHook::func = SKSE::GetTrampoline().write_call<5>(site.address(), DoorIdleHook::Thunk);
	}

	void BeginExit(RE::FormID source, RE::FormID destination)
	{
		partyExit = {};
		auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(source);
		auto* lists = RE::ProcessLists::GetSingleton();
		if (!door || !lists || !source || !destination) return;
		auto* room = door->GetParentCell();
		if (!room || !room->IsInteriorCell() || !room->IsAttached()) return;
		for (auto h : lists->highActorHandles) {
			auto actor = h.get();
			if (!actor || actor->GetParentCell() != room || !Following(actor.get())) continue;
			partyExit.routes.push_back(h);
		}
		logger::info("portal: followers leaving {:08X} -> {:08X} size {}",source,destination,partyExit.routes.size());
		if (partyExit.routes.empty()) return;
		partyExit.source = source;
		partyExit.destination = destination;
	}

	void PrepareWait()
	{
		partyExit = {};
		for (auto& a : approaching)
		{
			ReleaseApproach(a, a.handle.get().get(), false);
		}
		approaching.clear();
		for (auto& walk : walks) {
			auto actor = walk.actor.get();
			SettleWalk(walk, actor.get(), walk.passage);
		}
		// Do not force a package reevaluation while Skyrim changes schedules.
		shownCells.clear();
		arrivalMask.Clear();
		Reset();
	}

	void Retire(const Manager::Active& a_portal)
	{
		if ((walks.empty() && approaching.empty()) || FrameHooks::loadingSave.load() || timeSkip.Suspended()) return;
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* here = player ? player->GetParentCell() : nullptr;
		const bool live = here && here->IsAttached() && a_portal.cell && a_portal.cell->IsAttached();
		const Passage current{ live ? Scope::SpaceOf(here) : Space{}, live ? Scope::SpaceOf(a_portal.cell) : Space{},
			a_portal.sourceDoor, a_portal.linkedDoor, a_portal.generation };
		std::erase_if(approaching, [&](Approach& a) {
			if (a.pair.door != current.door || a.pair.generation != current.generation) return false;
			ReleaseApproach(a, a.handle.get().get());
			return true;
		});
		std::erase_if(walks, [&](Walk& walk) {
			if (walk.passage.door != current.door || walk.passage.linked != current.linked ||
				walk.passage.generation != current.generation)
				return false;
			auto actor = walk.actor.get();
			if (live) SettleWalk(walk, actor.get(), current);
			CancelWalk(walk, actor.get());
			if (actor) logger::info("portal: retired door walk {:08X} through {:08X}", actor->GetFormID(), current.door);
			if (actor) keptVisible.erase(actor->GetFormID());
			if (arrivalMask.passage == walk.passage) arrivalMask.Clear();
			return true;
		});
	}

	void Reset(const Manager::Active* a_crossing)
	{
		partyExit = {};
		for (auto& a : approaching)
			ReleaseApproach(a, a.handle.get().get());
		approaching.clear();
		arrivalMask.Clear();
		approachShapes.clear();
		approachDoor = 0;
		Passage crossing{};
		if (a_crossing && !walks.empty()) {
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* here = player ? player->GetParentCell() : nullptr;
			if (here && here->IsAttached() && a_crossing->cell && a_crossing->cell->IsAttached()) {
				crossing = { Scope::SpaceOf(here), Scope::SpaceOf(a_crossing->cell),
					a_crossing->sourceDoor, a_crossing->linkedDoor, a_crossing->generation };
			}
		}
		for (auto& walk : walks) {
			auto actor = walk.actor.get();
			// Skyrim has already taken this actor through. Leaving it at an
			// interpolated point can strand it on the wrong side of the wall.
			if (crossing.Valid() && actor && actor->IsAIEnabled() && !actor->GetCurrentScene() &&
				Scope::ValidPosition(walk.to) && WalkHandoff::CanFinish(walk.passage, crossing,
					ValidWalk(walk, actor.get()), !walk.held || walk.held == actor->GetCharController()) && FinishPoint(walk, actor.get())) {
				actor->SetPosition(walk.to, true);
				EndWalk(walk, actor.get());
			} else {
				CancelWalk(walk, actor.get());
			}
		}
		{
			std::scoped_lock lock(pacedLock);
			paced.clear();
			walks.clear();
		}
		arrivals.clear();
		lastFrame.clear();
		lastFrameDoors.clear();
		keptVisible.clear();
	}

	void Forget()
	{
		// The outgoing save's handles may already mean something else.
		walks.clear();
		approaching.clear();
		ClearDeferred();
		shownCells.clear();
		Reset();
		std::scoped_lock lock(pacedLock);
		paced.clear();
	}

	void Update(const std::vector<Doorway>& a_doorways, float a_delta)
	{
		if (timeSkip.Suspended()) return;
		struct Side
		{
			Passage passage;
			Doors::Mapping mapping;
			bool passable;
		};
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* here = player ? player->GetParentCell() : nullptr;
		auto* lists = RE::ProcessLists::GetSingleton();
		if (!here || !here->IsAttached() || !lists) {
			Reset();
			return;
		}
		const auto playerSpace = Scope::SpaceOf(here);
		std::vector<Side> sides;
		std::vector<Passage> doors;
		for (const auto& doorway : a_doorways) {
			const auto& pair = doorway.pair;
			const Passage passage{ playerSpace, Scope::SpaceOf(pair.cell), pair.sourceDoor, pair.linkedDoor, pair.generation };
			if (!passage.Valid() || !pair.cell->IsAttached()) {
				continue;
			}
			const auto access = DoorAccess(passage, doorway.passable);
			if (access == Access::Closed &&
				((passage.here.room && passage.there.world) ||
				 (passage.here.world && passage.there.room && UsingEntrance(pair))) &&
				DoorAccess(passage, true) == Access::Closed)
			{
				if (const auto found = Doors::TryCompute(pair))
				{
					// A follower may start its fade after the lock. Watch this pair without opening it.
					sides.push_back({passage, *found, false});
					continue;
				}
			}
			if (access != Access::Open)
			{
				// For a closing or locked pair, restore only the engine's own
				// marker before discarding the walk. Never touch a lost room.
				if (access == Access::Closed) Retire(pair);
				continue;
			}
			if (const auto found = Doors::TryCompute(pair)) {
				sides.push_back({ passage, *found, doorway.passable });
				doors.push_back(passage);
			}
		}
		if (sides.empty())
		{
			Reset();
			return;
		}
		std::ranges::sort(doors, {}, &Passage::door);
		if (std::exchange(lastFrameDoors, doors) != doors) {
			lastFrame.clear();
		}
		UpdateWalks(a_delta);
		ApproachDoors(sides, a_delta);

		std::unordered_map<RE::FormID, Seen> now;
		// Processing a walk can change the process list. Keep only weak handles.
		const auto& high = lists->highActorHandles;
		const std::vector<RE::ActorHandle> handles(high.begin(), high.end());
		for (auto& handle : handles) {
			auto actor = handle.get();
			auto* cell = actor ? actor->GetParentCell() : nullptr;
			if (!Scope::Belongs(actor.get(), cell) || !actor->Get3D() || actor->IsDead() ||
				actor->IsInRagdollState() || actor->IsOnMount()) {
				continue;
			}
			const auto space = Scope::SpaceOf(cell);
			if (space != playerSpace && std::ranges::none_of(a_doorways, [&](const auto& d) {
					return std::ranges::find(d.cells, cell) != d.cells.end();
				})) {
				continue;
			}
			if (std::ranges::none_of(sides, [&](const Side& side) {
					if (space != side.passage.here && space != side.passage.there) {
						return false;
					}
					const auto& map = side.mapping;
					const auto at = space == side.passage.here ? map.sourceCenter : map.toLinked * map.sourceCenter;
					const auto distance = actor->GetPosition().GetDistance(at);
					if (distance < WalkHandoff::ApproachRadius(false)) return true;
					return distance < WalkHandoff::ApproachRadius(true) && playerSpace.room &&
						space == side.passage.there && actor->IsPlayerTeammate() &&
						std::ranges::any_of(walks, [&](const Walk& w) {
							return w.passage == side.passage && w.destination == playerSpace;
						});
				})) {
				continue;
			}
			Seen seen{ space, handle, actor->GetPosition(), actor->GetAngleZ(), 0.f };
			actor->GetGraphVariableFloat("Speed", seen.speed);
			const auto before = lastFrame.find(actor->GetFormID());
			if (std::ranges::find(approaching, handle, &Approach::handle) == approaching.end() && before != lastFrame.end() &&
				before->second.actor.get().get() == actor.get() && before->second.space != space && !Walking(actor.get()))
			{
				const auto& old = before->second;
				for (const auto& side : sides) {
					if (!WalkHandoff::CanStart(side.passage, old.space, space, side.passable)) {
						continue;
					}
					if (DoorAccess(side.passage, side.passable) != Access::Open) continue;
					if (WalkHandoff::NativeStreetArrival(side.passage, old.space, space)) {
						// Leave the controller, heading, gravity and locomotion graph
						// with the engine. The old space can still own cached draw data.
						keptVisible.erase(actor->GetFormID());
						Manager::RefreshMergedShapes(side.passage.door);
						logger::info("portal: native street arrival {:08X} through {:08X}", actor->GetFormID(), side.passage.door);
						break;
					}
					const auto& mapping = side.mapping;
					const auto linkedCenter = mapping.toLinked * mapping.sourceCenter;
					const auto toSource = mapping.toLinked.Invert();
					const bool wentIn = old.space == playerSpace;
					const auto& door = wentIn ? mapping.sourceCenter : linkedCenter;
					const auto& exit = wentIn ? linkedCenter : mapping.sourceCenter;
					const auto native = seen.position;
					auto marker = native;
					auto start = wentIn ? mapping.toLinked * old.position : toSource * old.position;
					// An actor already on the way through this door may be far
					// enough ahead to let the next one start a separate stride.
					const bool busy = std::ranges::any_of(walks, [&](const Walk& other) {
						return other.passage == side.passage;
					});
					const bool occupied = std::ranges::any_of(handles, [&](const RE::ActorHandle& h) {
						auto other = h.get();
						if (!other || other.get() == actor.get() || !other->Get3D() ||
							Scope::SpaceOf(other->GetParentCell()) != space) return false;
						const auto diff = other->GetPosition() - marker;
						return WalkHandoff::LandingOccupied(std::hypot(diff.x, diff.y), std::abs(diff.z));
					});
					float paceLimit = 1000.f;
					Walk* leader = nullptr;
					bool waiting = false;
					RE::NiPoint3 aheadTo{};
					if (WalkHandoff::LeaveNative(busy, occupied)) {
						bool trailing = false;
						if (!wentIn && space.room && actor->IsPlayerTeammate() && OrdinaryWalk(actor.get())) {
							const auto leading = std::ranges::find_if(walks, [&](const Walk& w) {
								return w.passage == side.passage && w.destination == space;
							});
							const auto path = marker - start;
							const float run = std::hypot(path.x, path.y);
							auto first = leading != walks.end() ? leading->actor.get() : RE::NiPointer<RE::Actor>{};
							if (first && !leading->tandem && first->IsPlayerTeammate() && ValidWalk(*leading, first.get()) &&
							    run > 110.f && run < 400.f && std::abs(path.z) < 100.f) {
								const auto unit = RE::NiPoint3{ path.x / run, path.y / run, 0.f };
								// Keep the native marker when the leader reserved the next spot.
								const float setback = leading->reserved ? 0.f : 26.f;
								const auto to = marker - unit * setback;
								const auto onward = leading->to - leading->from;
								const auto forward = RE::NiPoint3{onward.x,onward.y,0.f} / std::max(1.f,std::hypot(onward.x,onward.y));
								aheadTo = leading->reserved ? leading->to : leading->to + forward * 40.f;
								const auto separation = leading->last - start;
								const auto gap = separation.Dot(unit);
								const auto lateral = separation.x * unit.y - separation.y * unit.x;
								const auto depth = -(to - mapping.sourceCenter).Dot(mapping.inward);
								const auto free = [&](const RE::NiPoint3& p) {
									if (player->GetPosition().GetDistance(p) < 68.f) return false;
									return std::ranges::none_of(handles, [&](const RE::ActorHandle& h) {
										auto a = h.get();
										if (!a || a.get() == actor.get() || a.get() == first.get() ||
										    a->GetParentCell() != cell || !a->Get3D()) return false;
										auto d = a->GetPosition() - p;
										return WalkHandoff::LandingOccupied(std::hypot(d.x, d.y), std::abs(d.z));
									});
								};
								const float finish = (aheadTo - to).Dot(unit);
								const bool clear = free(to) && free(aheadTo) && free(start);
								const bool floors = clear && HasFloor(cell,to) && HasFloor(cell,aheadTo);
								const bool aligned = finish >= 58.f && forward.Dot(unit) > .80f;
								waiting = aligned && WalkHandoff::WaitForSpace(gap, lateral, depth, run - setback, floors) &&
								          free(native) && HasFloor(cell,native) && actor->Get3D() && actor->Get3D()->parent;
								trailing = waiting || (aligned && WalkHandoff::CanTrail(gap, lateral, depth, run - setback, floors));
								if (!trailing) logger::info("portal: leaving follower arrival to Skyrim, clear={} supported={} finish={:.1f}",clear,floors,finish);
								logger::info("portal: companion spacing {:08X} gap={:.1f} lateral={:.1f} inside={:.1f} stride={:.1f} clear={}",
								    actor->GetFormID(), gap, lateral, depth, run - setback, trailing);
								if (trailing) {
									marker = to;
									const float remaining = leading->last.GetDistance(aheadTo);
									paceLimit = std::min(leading->speed, (run - setback) / (remaining / leading->speed + .25f));
									if (!(paceLimit >= 40.f)) trailing = false;
									else leader = &*leading;
								}
							}
						}
						if (!trailing) {
							if (!wentIn && space.room && OrdinaryWalk(actor.get())) KeepVisible(actor.get());
							else keptVisible.erase(actor->GetFormID());
							Manager::RefreshMergedShapes(side.passage.door);
							break;
						}
					}
					// Check the native arrival point before mapping back through
					// a door. Keep an unsupported street transfer native.
					if (wentIn && cell->IsExteriorCell() && !StreetGround::SupportsMarker(cell, marker)) continue;
					auto* body = actor->GetCharController();
					if (!OrdinaryWalk(actor.get()) || !body || !body->GetHavokWorld() ||
						body->GetHavokWorld() != cell->GetbhkWorld() || !(body->gravity > 0.f)) continue;
					const float approach = old.position.GetDistance(door);
					const float landing = marker.GetDistance(exit);
					const float length = start.GetDistance(marker);
					const float rise = std::abs(start.z - marker.z);
					if (!ActorPolicy::ShortWalk(approach, landing, length, rise)) {
						if (!leader) continue;
						const auto offset = start - mapping.sourceCenter;
						const auto normal = mapping.inward;
						const float lateral = std::abs(offset.x * normal.y - offset.y * normal.x);
						if (!WalkHandoff::TrailingApproach(approach, offset.Dot(normal), lateral,
							mapping.halfWidth, landing, length, rise)) continue;
					}
					bool reserve = false;
					if (!leader && !wentIn && space.room && actor->IsPlayerTeammate() &&
						std::ranges::any_of(handles, [&](const RE::ActorHandle& h) {
							auto next = h.get();
							return next && next.get() != actor.get() && next->IsPlayerTeammate() &&
								Scope::SpaceOf(next->GetParentCell()) == old.space && next->GetPosition().GetDistance(door)<420.f;
						})) {
						const auto along = marker-start;
						// Leave the actual teleport marker free for the next actor.
						// The dog and humanoid can collide even when the two model
						// origins fit. Check the intervening floor as well as the end.
						auto axis = RE::NiPoint3{along.x,along.y,0.f}/std::max(1.f,std::hypot(along.x,along.y));
						const auto supported = [&](float step) {
							const auto probe = marker + axis * step;
							return HasFloor(cell,probe) && WalkableLanding(cell,probe);
						};
						if (supported(32.f) && supported(64.f)) {
							for (float room : {112.f,96.f}) {
								const auto extra = marker + axis * room;
								if (extra.GetDistance(player->GetPosition()) <= 90.f || extra.GetDistance(start) >= 395.f ||
								    !ClearStep(actor.get(),extra) || !supported(room)) continue;
								reserve = true;
								marker = extra;
								break;
							}
						}
					}
					const auto floor = !wentIn && space.room ? TraceFloor(mapping,cell,side.passage.linked,start,marker) : Footing{};
					if (floor.ready) marker.z = floor.height[Footing::last];
					else if (std::abs(start.z - marker.z) < 100.0f) start.z = marker.z;
					if (!floor.ready && (waiting || (!wentIn && space.room && side.passage.there.world))) {
						logger::info("portal: native arrival {:08X}, approach lacks continuous floor",actor->GetFormID());
						// Do not substitute a flat walk for missing exterior support.
						Manager::RefreshMergedShapes(side.passage.door);
						continue;
					}
					logger::info("portal: floor {:08X} sampled={} from={:.1f} to={:.1f} reserve={}",actor->GetFormID(),floor.ready,start.z,marker.z,reserve);
					const bool needsWalk = start.GetDistance(marker) > 10.0f;
					const bool projected = needsWalk && !wentIn && space.room && side.passage.there.world;
					if (projected && (!floor.ready || !actor->Get3D()->parent ||
					    !WalkableLanding(cell,marker) || !ClearStep(actor.get(),marker))) {
						logger::info("portal: native arrival {:08X}, no clear indoor landing", actor->GetFormID());
						continue;
					}
					// Check both points before touching the actor's graph or heading.
					if (needsWalk && wentIn && cell->IsExteriorCell() && !StreetGround::SupportsMarker(cell, start)) continue;
					// DoorIdleHook keeps the usual reach for the door from starting; one started some
					// other way (not every NPC came in through that handler: Jon Battle-Born, following
					// Carlotta in, didn't) would play on through the walk below.
					auto* skeleton = actor->Get3D();
					const bool canine = skeleton->GetObjectByName("Canine_LFrontLegToe") &&
						skeleton->GetObjectByName("Canine_RFrontLegToe") && skeleton->GetObjectByName("Canine_LBackLegToe") &&
						skeleton->GetObjectByName("Canine_RBackLegToe");
					actor->NotifyAnimationGraph(canine ? "IdleStop" : "IdleForceDefaultState");
					// The engine's own transition has already put the actor at the door's marker on the
					// new side; it is moved back to where it stood in front of the door (mapped through
					// the pair) and walked from there to that marker, so it doesn't jump in the picture.
					// The walk ends on the marker because that is where the AI's path through the door
					// goes on from: ended a step past the door plane instead, short of the marker, the
					// NPC stood there for one and a half seconds before its AI walked it on.
					const auto  depthOf = [&](const RE::NiPoint3& a_source) {  // > 0: remote side
						const auto offset = a_source - mapping.sourceCenter;
						return offset.x * mapping.inward.x + offset.y * mapping.inward.y;
					};
					const float startDepth = depthOf(wentIn ? old.position : toSource * old.position);
					const float markerDepth = depthOf(wentIn ? toSource * marker : marker);
					seen.position = marker;
					seen.heading = std::atan2(marker.x - start.x, marker.y - start.y);
					if (needsWalk) {
						auto* controller = actor->GetCharController();
						// At its own pace: someone running in runs on, someone who stopped at the door walks.
						const bool fromRest = !(old.speed > 30.f && old.speed <= 1000.f);
						const float speed = std::min(fromRest ? kWalkSpeed : old.speed, paceLimit);
						const float depth = startDepth - markerDepth;
						RE::ActorHandle ahead;
						if (leader) {
							ahead = leader->actor;
							leader->tandem = true;
							if (!leader->reserved) leader->native = leader->to;
							const auto tail = leader->to - leader->from;
							const auto longer = aheadTo - leader->from;
							leader->crossAt *= std::hypot(tail.x,tail.y) / std::max(1.f,std::hypot(longer.x,longer.y));
							leader->to = aheadTo;
						}
						walks.push_back({ actor->GetHandle(), side.passage.door, start, marker, seen.heading, controller ? controller->gravity : 1.0f, fromRest, wentIn,
							std::abs(depth) > .01f ? std::clamp(startDepth / depth, 0.f, 1.f) : .5f, false, speed, side.passage, space, start });
						walks.back().floor = floor;
						walks.back().reserved = reserve;
						walks.back().native = native;
						walks.back().canine = canine;
						if (ahead) {
							walks.back().tandem = true;
							walks.back().ahead = ahead;
						}
						walks.back().waiting = waiting;
						walks.back().projected = projected;
						walks.back().landing = marker;
						if (projected) {
							actor->SetPosition(marker,true);
						} else if (waiting) walks.back().last = native;
						else actor->SetPosition(start, true);
						// The graph can poll the speed channel during moveStart itself.
						std::scoped_lock lock(pacedLock);
						paced.emplace_back(actor.get(), waiting ? 0.f : speed);
						seen.position = start;
					} else {
						seen.heading = old.heading + (wentIn ? mapping.yawDelta : -mapping.yawDelta);
						actor->SetPosition(seen.position, true);
					}
					actor->SetHeading(seen.heading);
					if (wentIn) {
						actor->MoveToHigh();  // the engine demotes NPCs entering a cell that isn't the player's
					}
					if (needsWalk) {
						SupportWalk(walks.back(), actor.get());
						walks.back().stride.wasMoving = actor->IsMoving();
						if (!waiting) actor->NotifyAnimationGraph("moveStart");
					}
					// The engine places a moved actor's 3D at its next update; until then the 3D, already
					// under the new space's node, kept the old space's coordinates: drawn thousands of
					// units off for a frame (seen as a head alone at the door), and coming out, hidden by
					// the engine's actor cull for one more frame over its stale bounds.
					actor->Update3DPosition(true);
					if (auto* root = actor->Get3D()) {
						RE::NiUpdateData update;
						root->Update(update);
					}
					if (projected || waiting) ShowApproach(actor.get(), start);
					KeepVisible(actor.get());
					arrivals.push_back({ actor->GetHandle(), side.passage.door });
					Manager::RefreshMergedShapes(side.passage.door);
					++carried;
					lastCarried = std::format("{} {} at ({:.0f},{:.0f},{:.0f})", actor->GetDisplayFullName(), wentIn ? "in" : "out", seen.position.x, seen.position.y, seen.position.z);
					logger::info("portal: carried {} through the door {:08X}", lastCarried, side.passage.door);
					break;
				}
			}
			now.emplace(actor->GetFormID(), seen);
		}
		// Build the mask on the main thread after advancing existing walks
		// and detecting new ones. A merged room has its own shape routing.
		arrivalMask.Clear();
		approachShapes.clear();
		approachDoor = 0;
		if (!walks.empty() || !approaching.empty())
		{
			if (const auto active = Manager::ActivePortal(); active && ::Render::Backend::CanMaskGate()) {
				for (const auto& side : sides) {
					const auto& passage = side.passage;
					if (!side.passable || passage.door != active->sourceDoor ||
						passage.linked != active->linkedDoor || passage.generation != active->generation) {
						continue;
					}
					const auto& map = side.mapping;
					for (const auto& a : approaching)
					{
						if (a.pair != passage || a.awaitingFloor) continue;
						const float depth = (a.position - map.sourceCenter).Dot(map.inward);
						if (std::abs(depth) > 80.f) continue;
						auto actor = a.handle.get();
						if (!actor || !actor->Get3D()) continue;
						if (!a.arrived)
						{
							approachDoor = passage.door;
							RE::BSVisit::TraverseScenegraphGeometries(actor->Get3D(), [](RE::BSGeometry* shape) {
								approachShapes.insert(shape);
								return RE::BSVisit::BSVisitControl::kContinue;
							});
						} else
						{
							arrivalMask.passage = passage;
							arrivalMask.center = map.sourceCenter;
							arrivalMask.normal = map.inward;
							arrivalMask.depth = std::max(arrivalMask.depth, depth + 80.f);
							RE::BSVisit::TraverseScenegraphGeometries(actor->Get3D(), [](RE::BSGeometry* shape) {
								arrivalMask.shapes.insert(shape);
								return RE::BSVisit::BSVisitControl::kContinue;
							});
						}
					}
					for (const auto& walk : walks)
					{
						if (walk.wentIn || walk.passage != passage) continue;
						auto actor = walk.actor.get();
						if (!ValidWalk(walk, actor.get())) continue;
						const float depth = WalkHandoff::ArrivalDepth(walk.passage, passage, walk.destination,
							((walk.waiting ? walk.from : walk.last) - map.sourceCenter).Dot(map.inward));
						if (depth <= 0.f) continue;
						arrivalMask.passage = passage;
						arrivalMask.center = map.sourceCenter;
						arrivalMask.normal = map.inward;
						arrivalMask.depth = std::max(arrivalMask.depth, depth);
						RE::BSVisit::TraverseScenegraphGeometries(actor->Get3D(), [](RE::BSGeometry* shape) {
							arrivalMask.shapes.insert(shape);
							return RE::BSVisit::BSVisitControl::kContinue;
						});
					}
					break;
				}
			}
		}
		lastFrame = std::move(now);
		UpdateVisible();
	}

	// Only shorten fades for actors by our active doorways or in a newly
	// displayed space. Fast travel and scripted teleports retain native fades.
	void NoFades()
	{
		// The people of a space the player has just walked into were on screen all along: the engine,
		// raising them to high process as it takes the space over, faded them in again (in
		// Warmaiden's, the smith behind the counter see-through for most of a second). Outdoors the
		// cells around the player's are taken over too.
		const auto now = std::chrono::steady_clock::now();
		std::erase_if(shownCells, [&](const auto& a_shown) { return now >= a_shown.second; });
		auto* lists = RE::ProcessLists::GetSingleton();
		if (!lists || (lastFrame.empty() && shownCells.empty() && keptVisible.empty())) {
			return;
		}
		for (auto& handle : lists->highActorHandles) {
			auto  actor = handle.get();
			auto* process = actor ? actor->GetActorRuntimeData().currentProcess : nullptr;
			auto* high = process ? process->high : nullptr;
			using Fade = RE::HighProcessData::FADE_STATE;
			if (!high || (high->fadeState != Fade::kTeleportOut && high->fadeState != Fade::kTeleportIn &&
				high->fadeState != Fade::kIn) || !Scope::Belongs(actor.get(), actor->GetParentCell())) {
				continue;
			}
			const auto space = Scope::SpaceOf(actor->GetParentCell());
			const auto it = lastFrame.find(actor->GetFormID());
			const bool atDoor = it != lastFrame.end() && OrdinaryWalk(actor.get()) &&
				it->second.actor.get().get() == actor.get() &&
				it->second.space == space && actor->GetPosition().GetDistance(it->second.position) < 70.f;
			// Do not collapse two consecutive transfers onto the same street
			// marker. Let the engine finish its own short door fade on both sides.
			if (atDoor && high->fadeState != Fade::kIn &&
			    std::ranges::find(approaching, handle, &Approach::handle) == approaching.end() &&
			    std::ranges::any_of(lastFrameDoors, [&](const Passage& door) {
				    return WalkHandoff::NativeStreetArrival(door, door.there, door.here) &&
				           (high->fadeState == Fade::kTeleportOut ? space == door.there : space == door.here);
			    })) {
				keptVisible.erase(actor->GetFormID());
				continue;
			}
			if (high->fadeState == Fade::kTeleportOut && std::ranges::any_of(approaching, [&](const Approach& a) {
					return a.handle == handle && FadingAt(actor.get(), a.pair);
				}))
				continue;
			// A door request can arrive between the update and this draw.
			// Leave a full fade for the next update to examine before shortening it.
			if (atDoor && high->fadeState == Fade::kTeleportOut && actor->IsPlayerTeammate() &&
				std::ranges::any_of(lastFrameDoors, [&](const Passage& door) {
					return door.here.room && space == door.there && FadingAt(actor.get(), door);
				}))
				continue;
			if (high->fadeState == Fade::kTeleportOut && atDoor)
			{
				high->fadeAlpha = std::min(high->fadeAlpha, 0.01f);
				KeepVisible(actor.get());
			} else if ((high->fadeState == Fade::kTeleportIn && atDoor) ||
					   (high->fadeState == Fade::kIn && std::ranges::any_of(shownCells, [&](const auto& shown) {
							return shown.first == actor->GetParentCell()->GetFormID();
						})))
			{
				KeepVisible(actor.get());
			}
		}
		for (auto& [id, until] : shownCells) {
			auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(id);
			if (!cell || !cell->IsAttached()) {
				continue;
			}
			auto* loaded = cell->GetRuntimeData().loadedData;
			if (auto* cell3D = loaded ? loaded->cell3D.get() : nullptr) {
				ShowFadedIn(cell3D);
			}
		}
	}

	void ShowAtOnce(RE::TESObjectCELL* a_cell, float a_seconds)
	{
		if (!a_cell) {
			return;
		}
		const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(a_seconds * 1000.0f));
		const auto it = std::ranges::find(shownCells, a_cell->GetFormID(), &decltype(shownCells)::value_type::first);
		if (it == shownCells.end()) {
			shownCells.emplace_back(a_cell->GetFormID(), until);
		} else {
			it->second = std::max(it->second, until);
		}
	}

	bool CrossingDoor(RE::FormID door)
	{
		return door && approachDoor == door;
	}
	bool CrossingShape(const RE::BSGeometry* shape)
	{
		return approachShapes.contains(shape);
	}

	bool IsArrivingShape(const RE::BSGeometry* a_shape)
	{
		return arrivalMask.depth > 0.f && arrivalMask.shapes.contains(a_shape);
	}

	std::optional<std::array<float, 4>> PassagePlane(const Manager::Active& a_portal,
		RE::TESObjectREFR* a_door, const RE::NiPoint3& a_eye)
	{
		if (!a_door) return std::nullopt;
		const auto leaves = Doors::SwungAwayPlane(a_door, a_eye);
		const auto& mask = arrivalMask;
		const auto& n = mask.normal;
		if (mask.depth <= 0.f || mask.passage.door != a_portal.sourceDoor ||
			mask.passage.linked != a_portal.linkedDoor || mask.passage.generation != a_portal.generation ||
			n.Dot(mask.center - a_eye) <= 0.f) {
			return leaves;
		}
		float depth = mask.depth;
		if (leaves) {
			const auto& [x, y, z, d] = *leaves;
			depth = std::max(depth, d - RE::NiPoint3{ x, y, z }.Dot(mask.center));
		}
		return std::array<float, 4>{ n.x, n.y, n.z, n.Dot(mask.center) + depth };
	}

	void BeforeRender()
	{
		if (timeSkip.Suspended()) return;
		if (arrivalMask.depth > 0.f) {
			for (const auto& walk : walks) {
				if (!walk.wentIn && walk.passage == arrivalMask.passage) {
					auto actor = walk.actor.get();
					if (ValidWalk(walk, actor.get())) {
						if (walk.projected) ShowApproach(actor.get(),walk.last);
						Render::ShowActor(actor.get());
					}
				}
			}
		}
		NoFades();
		UpdateVisible();
	}

	void MergedOverrides(RE::FormID a_door, std::vector<RE::NiAVObject*>& a_withWorld, std::vector<RE::NiAVObject*>& a_withRoom)
	{
		for (auto& walk : walks) {
			auto  actor = walk.actor.get();
			auto* object = actor ? actor->Get3D() : nullptr;
			if (object && walk.door == a_door && !walk.crossed && ValidWalk(walk, actor.get())) {
				(walk.wentIn ? a_withWorld : a_withRoom).push_back(object);
			}
		}
	}

	json Status()
	{
		return { { "tracked", lastFrame.size() }, { "carried", carried }, { "last", lastCarried } };
	}
}
