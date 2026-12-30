#include "Portal/Travel.h"
#include "Portal/ActorScope.h"
#include "Portal/DoorPolicy.h"
#include "Portal/RemoteCell.h"
#include "Portal/TimeSkip.h"
#include "Portal/WindowPhysics.h"
#include "Portal/RoomRecord.h"

#include "FrameHooks.h"
#include "Hooks.h"
#include "Paths.h"
#include "Portal/ArrivalLights.h"
#include "Portal/CameraLimit.h"
#include "Portal/CullingProcess.h"
#include "Portal/ItemTravel.h"
#include "Portal/LightScene.h"
#include "Portal/NpcTravel.h"
#include "Probe.h"
#include "Render/Backend.h"

namespace
{
	using Clock = std::chrono::steady_clock;

	// ID 13363 (TES: show/hide the loading screen) returns without showing it while this is set.
	REL::Relocation<bool*> skipLoadScreen{ REL::RelocationID(514187, 400337) };
	// Set while the loading screen is up (written by ID 13363).
	REL::Relocation<bool*> loadScreenUp{ REL::RelocationID(514186, 400336) };

	struct Trace
	{
		bool                     running = false;
		Clock::time_point        start;
		Clock::time_point        lastFrame;
		RE::FormID               fromCell = 0;
		RE::FormID               door = 0;
		std::uint32_t            frames = 0;
		double                   worstFrameMs = 0.0;
		double                   arrivedMs = -1.0;
		std::vector<std::string> events;
	};
	Trace                                  trace;
	json                                   lastResult;
	std::optional<Portal::Manager::Active> pending;
	// `pending` for the present thread, which mustn't take `lock`: the main thread holds it through
	// every teleport, also one with a loading screen, whose frames are presented from another thread
	// while the main thread waits for the loads; that wait never ended (a moveto out of a building).
	std::atomic<bool>                      resetOnLoad{ false };
	std::atomic<bool>                      pendingSet = false;
	bool                                   pendingLimitsCamera = true;
	float                                  pendingCameraFloor = 0.0f;
	bool                                   pendingExact = false;  // see Request
	std::optional<RE::NiPoint3>            exactArrival;          // see Begin
	std::optional<RE::NiPoint3>            mappedPlace;           // where the trip carries the player, exactly
	bool                                   settleMapped = false;  // ... and they are put there after the teleport (ProcessTeleportHook)
	constexpr float                        kCameraEaseSeconds = 0.3f;
	constexpr float                        kArrivalStep = 12.0f;
	constexpr float                        kPlayerRadius = 20.0f;
	std::optional<float>                   arrivalYaw;  // heading to set once the teleport has run
	// The doorway the player came out of: the camera is let out again as they walk away from it.
	struct Arrival
	{
		RE::NiPoint3      center;
		RE::NiPoint3      inward;
		Clock::time_point at;
		RE::FormID        door = 0;  // the doorway came out of, kept open until the player is through
		bool              limitCamera = true;  // the camera was pulled in and is let out again
		float             cameraFloor = 0.0f;  // ... but never closer than this
		float             clear = 0.0f;  // depth at which the player no longer touches the door
		float             halfWidth = 0.0f, halfHeight = 0.0f;  // of the doorway
		std::optional<float> firstDepth;  // where the player stood in the first frame after it
		std::optional<Clock::time_point> released;  // when the doorway behind got its own camera stop
	};
	std::optional<Arrival> arrival;
	bool                   leftExterior = false;  // the trip in progress began outdoors
	RE::TESObjectCELL*     tripTo = nullptr;      // where the trip in progress goes (the door pair's cell)
	// Through a city gate: the cell of the gate walked through, which the view back will show.
	RE::TESObjectCELL*     gateSide = nullptr;
	// After a trip through a city gate, the cells of the worldspace left are purged (Update) once
	// the loads the trip set off are done, and only then is the view back attached. Purged and
	// attached in the frame of arrival, with references of the new space still loading on worker
	// threads (the trip doesn't wait for them, WaitForLoadsHook), the engine crashed now and then
	// (ID 15328 in a loader task, ID 35567 under RemoteCell::AttachOne: the save's change-form
	// list both go through, half rebuilt).
	std::optional<std::chrono::steady_clock::time_point> purgeDeadline;
	constexpr std::chrono::milliseconds                   kPurgeWaitMax{ 4000 };
	// The view back through a gate whose side was kept (no purge): a few frames after the arrival,
	// not in its frame, which is long already.
	constexpr float kGateSideHoldoff = 0.1f;

	// Whether the task pool (*ID 411121) has loads queued or running: what ID 75708 waits for
	// (its pending count, vfunc 0x80; its queue's, vfunc 0x18 of the object at +0xE0; and the
	// optional check at +0xF0).
	bool LoadsPending()
	{
		static REL::Relocation<std::byte**> pool{ REL::RelocationID(524542, 411121) };
		auto* taskPool = *pool;
		if (!taskPool) {
			return false;
		}
		using Count_t = std::int32_t (*)(void*);
		const auto Vfunc = [](void* a_object, std::size_t a_offset) { return reinterpret_cast<Count_t>((*reinterpret_cast<std::uintptr_t**>(a_object))[a_offset / 8]); };
		if (Vfunc(taskPool, 0x80)(taskPool) != 0) {
			return true;
		}
		if (auto* queue = *reinterpret_cast<void**>(taskPool + 0xE0); queue && Vfunc(queue, 0x18)(queue) != 0) {
			return true;
		}
		auto* extra = *reinterpret_cast<std::int32_t (**)()>(taskPool + 0xF0);
		return extra && extra() != 0;
	}
	std::recursive_mutex                   lock;

	double Ms(Clock::duration a_duration)
	{
		return std::chrono::duration<double, std::milli>(a_duration).count();
	}

	std::string OpenMenus()
	{
		auto*       ui = RE::UI::GetSingleton();
		std::string open;
		for (const std::string_view name : { RE::LoadingMenu::MENU_NAME, RE::FaderMenu::MENU_NAME, std::string_view("LoadWaitSpinner") }) {
			if (ui && ui->IsMenuOpen(name)) {
				open += std::format("{} ", name);
			}
		}
		return open;
	}

	void Note(const std::string& a_what)
	{
		const auto at = Ms(Clock::now() - trace.start);
		trace.events.push_back(std::format("{:7.1f} ms: {}", at, a_what));
		logger::info("travel: {:7.1f} ms: {}", at, a_what);
	}

	// The door the player came out of stands open behind them, like the one they walked into,
	// until they have stepped out of its way (CameraLimit): no collision (they are standing in its
	// doorway, the camera just behind them), not drawn.
	Portal::Doors::OpenState arrivalDoor;

	void SetArrivalDoorOpen(bool a_open)
	{
		if (a_open && arrival) {
			Portal::Doors::Open(RE::TESForm::LookupByID<RE::TESObjectREFR>(arrival->door), arrivalDoor, true);
		} else if (!a_open) {
			Portal::Doors::Close(arrivalDoor);
		}
	}

	// How far a door's collision reaches past its centre (a_center) towards a_inward, at a_height: a
	// ray from that side back through the door, to the first body of a thing (not a person, not the land). Not only
	// the door's own: a gate's thick arch may be a static of its own, and placed short of it the
	// player was pushed out of it just the same.
	std::optional<float> CollisionReach(RE::TESObjectREFR* a_door, const RE::NiPoint3& a_center, const RE::NiPoint3& a_inward, float a_height)
	{
		auto* cell = a_door ? a_door->GetParentCell() : nullptr;
		auto* world = cell ? cell->GetbhkWorld() : nullptr;
		if (!world) {
			return std::nullopt;
		}
		constexpr float kSpan = 80.0f;
		const float     scale = RE::bhkWorld::GetWorldScale();
		RE::NiPoint3    from = a_center + a_inward * kSpan;
		RE::NiPoint3    to = a_center - a_inward * kSpan;
		from.z = to.z = a_height;
		for (int i = 0; i < 8; ++i) {
			RE::bhkPickData pick;
			pick.rayInput.from = RE::hkVector4(from.x * scale, from.y * scale, from.z * scale, 0.0f);
			pick.rayInput.to = RE::hkVector4(to.x * scale, to.y * scale, to.z * scale, 0.0f);
			pick.rayInput.filterInfo.SetCollisionLayer(RE::COL_LAYER::kCharController);
			if (!world->PickObject(pick) || !pick.rayOutput.HasHit() || !pick.rayOutput.rootCollidable) {
				return std::nullopt;
			}
			const auto hit = from + (to - from) * pick.rayOutput.hitFraction;
			auto*      ref = RE::TESHavokUtilities::FindCollidableRef(*pick.rayOutput.rootCollidable);
			if (ref && !ref->As<RE::Actor>()) {
				return (hit.x - a_center.x) * a_inward.x + (hit.y - a_center.y) * a_inward.y;
			}
			from = hit - a_inward;  // someone in the doorway, or the land rising there
			if ((from - to).Dot(a_inward) <= 0.0f) {
				return std::nullopt;
			}
		}
		return std::nullopt;
	}

	// The floor's height under a_place in a_cell, from a step above it to a_below under it.
	std::optional<float> FloorUnder(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_place, float a_below)
	{
		constexpr float kStep = 30.0f;
		const float     scale = RE::bhkWorld::GetWorldScale();
		RE::bhkPickData pick;
		pick.rayInput.from = RE::hkVector4(a_place.x * scale, a_place.y * scale, (a_place.z + kStep) * scale, 0.0f);
		pick.rayInput.to = RE::hkVector4(a_place.x * scale, a_place.y * scale, (a_place.z - a_below) * scale, 0.0f);
		pick.rayInput.filterInfo.SetCollisionLayer(RE::COL_LAYER::kCharController);
		auto* world = a_cell ? a_cell->GetbhkWorld() : nullptr;
		if (!world || !world->PickObject(pick) || !pick.rayOutput.HasHit()) {
			return std::nullopt;
		}
		return a_place.z + kStep - (kStep + a_below) * pick.rayOutput.hitFraction;
	}

	// This engine call fills queuedTargetLoc. The actual move runs separately.
	// Leave any earlier trip (including one requested by a script) alone.
	bool QueueDoor(RE::TESObjectREFR* a_door)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* base = a_door && a_door->GetBaseObject() ? a_door->GetBaseObject()->As<RE::TESObjectDOOR>() : nullptr;
		if (!player || !base || a_door->IsDeleted() || a_door->IsDisabled()) {
			return false;
		}
		auto& queued = player->GetPlayerRuntimeData().queuedTargetLoc;
		if (queued.isValid) {
			return false;
		}
		const auto* link = a_door->extraList.GetByType<RE::ExtraTeleport>();
		if (!link || !link->teleportData || !link->teleportData->linkedDoor.get()) {
			return false;
		}
		REL::Relocation<void (*)(RE::TESObjectDOOR*, RE::RefHandle*)> teleportThroughDoor{ REL::RelocationID(17523, 17924) };
		RE::RefHandle handle = a_door->GetHandle().native_handle();
		teleportThroughDoor(base, &handle);
		return queued.isValid;
	}

	// Queues the engine's own door teleport, without its fade and loading screen, and points it at
	// the place the player is walking to on the other side instead of the door's marker.
	bool Begin(const Portal::Manager::Active& a_portal, bool a_limitCamera)
	{
		using Portal::Manager::Crossing;
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->GetParentCell() || player->GetPlayerRuntimeData().queuedTargetLoc.isValid) {
			return false;
		}
		// The grid this space hands over or takes back is whole when the crossing looks at it.
		Portal::RemoteCell::AttachDeferredGrid(true);
		const auto crossing = Portal::Manager::CheckCrossing(a_portal);
		if (crossing == Crossing::stale) {
			return false;
		}
		const bool entrance = crossing == Crossing::entrance;
		RE::NiPointer<RE::TESObjectREFR> source(RE::TESForm::LookupByID<RE::TESObjectREFR>(a_portal.sourceDoor));
		auto* door = source.get();
		if (!door) {
			return false;
		}
		Portal::Doors::Mapping mapping;
		try {
			mapping = Portal::Doors::Compute(a_portal);
		} catch (const std::exception& e) {
			logger::warn("travel: door pair unusable: {}", e.what());
			if (entrance) {
				Portal::Manager::RenderFailed("invalid entrance mapping");
			}
			return false;
		}
		auto& queued = player->GetPlayerRuntimeData().queuedTargetLoc;
		const auto target = Portal::ActorScope::SpaceOf(a_portal.cell);
		const auto expected = [&]() {
			return queued.isValid && Portal::DoorPolicy::MatchesTrip(target, queued.isValid,
			    queued.world ? queued.world->GetFormID() : 0,
			    !queued.world && queued.interior ? queued.interior->GetFormID() : 0);
		};
		// Keep ownership of an entrance until the engine accepts its actual
		// destination. No item moves, arrival state or screen suppression on refusal.
		if (entrance) {
			if (!Portal::ActorScope::ValidPosition(mapping.toLinked * player->GetPosition()) ||
			    !Portal::ActorScope::ValidPosition(mapping.toLinked * mapping.sourceCenter) ||
			    !Portal::ActorScope::ValidPosition(mapping.toLinked.rotate * mapping.inward) ||
			    !std::isfinite(mapping.yawDelta) || !QueueDoor(door) || !expected()) {
				logger::warn("travel: entrance {:08X} to {:08X} unavailable, leaving travel to Skyrim", a_portal.sourceDoor, a_portal.linkedDoor);
				Portal::Manager::RenderFailed("entrance teleport declined or redirected");
				return false;
			}
			// Notify while the preview still owns its scene and lights. A script
			// may cancel, replace the trip, block the door or start a reload.
			const auto requested = queued;
			Portal::Manager::TellOfCrossing(door);
			if (resetOnLoad.load() || Portal::Manager::CheckCrossing(a_portal) != Crossing::entrance) {
				return false;
			}
			if (!Portal::DoorPolicy::SameTrip(requested, queued)) {
				Portal::Manager::RenderFailed("entrance travel changed on activation");
				return false;
			}
		}
		Portal::RemoteCell::ForgetScriptsToTell();
		trace = {};
		trace.running = true;
		trace.start = trace.lastFrame = Clock::now();
		trace.door = door->GetFormID();
		trace.fromCell = player->GetParentCell() ? player->GetParentCell()->GetFormID() : 0;
		Note(std::format("crossing door {:08X} from {} (menus: {})", trace.door, Probe::DescribeCell(player->GetParentCell()), OpenMenus()));

		// The cell goes back to the engine first: the teleport attaches it as the current cell.
		// Into, out of or within a building: the rooms kept behind the other doors of the space left
		// stay. Through a city gate they go, as before: the land behind the gate is a load of its own.
		// While the space walked into is still behind its door.
		Portal::ItemTravel::BeforeCrossing(a_portal, mapping);
		auto* leaving = player->GetParentCell();
		const bool keepRooms = leaving && a_portal.cell && (leaving->IsInteriorCell() || a_portal.cell->IsInteriorCell());
		Portal::NpcTravel::Reset(&a_portal);
		Portal::Manager::ReleaseAll("player walked through the doorway", 3.0f, a_portal.cell != nullptr, keepRooms);
		if (!entrance) {
			// Preserve the original handoff and activation order in cities.
			Portal::Manager::TellOfCrossing(door);
			if (!QueueDoor(door)) {
				trace.running = false;
				return false;
			}
		}
		*skipLoadScreen = true;

		// The queued teleport puts the player on the door's marker. Seamless: they come out where
		// they walked in, mapped through the door pair, facing the same way relative to the door.
		auto&      queuedPos = queued.location;
		auto&      queuedAngle = queued.angle;
		const auto marker = queuedPos;

		RE::NiPoint3 inwardInside = mapping.toLinked.rotate * mapping.inward;
		inwardInside.z = 0.0f;
		inwardInside.Unitize();
		// The engine's teleport is sent a little further in than the exact mapping, clear of the far
		// door's plane; it settles the player somewhere near that (ENGINE.md). They are put where
		// the mapping has them afterwards (settleMapped).
		mappedPlace = mapping.toLinked * player->GetPosition();
		queuedPos = *mappedPlace + (pendingExact ? RE::NiPoint3{} : inwardInside * kArrivalStep);
		if (!pendingExact) {
			// Carried through before reaching the door (in first person as soon as the camera reaches
			// the doorway's picture, PortalManager's Approach), the mapped position is still short
			// of the far door: inside the far building's wall. A little past its plane instead.
			constexpr float kPastFarDoor = 2.0f;
			const auto      farCenter = mapping.toLinked * mapping.sourceCenter;
			float           wanted = kPastFarDoor;
			// A city gate is thick, its collision reaching well past the plane: come out there, the
			// engine pushed the player out of it to whichever side was nearer, and put on the gate's
			// far side (in front of Whiterun's gate, walking out of the city) the next step carried
			// them through again. Past its collision instead, by about the player's radius.
			auto* here = player->GetParentCell();
			if (here && !here->IsInteriorCell() && a_portal.cell && !a_portal.cell->IsInteriorCell()) {
				if (const auto reach = CollisionReach(RE::TESForm::LookupByID<RE::TESObjectREFR>(a_portal.linkedDoor), farCenter, inwardInside, queuedPos.z + 60.0f)) {
					wanted = std::max(wanted, *reach + kPlayerRadius);
				}
			}
			const float past = (queuedPos.x - farCenter.x) * inwardInside.x + (queuedPos.y - farCenter.y) * inwardInside.y;
			if (past < wanted) {
				queuedPos += inwardInside * (wanted - past);
			}
		}
		// Height: walking into a merged doorway, the player is on the exterior's ground behind the
		// door (inside the building's shell), which needn't be level with the room's floor; arriving
		// 160 units up put them on Alvor's upper floor. Near the door the floor is the marker's.
		exactArrival.reset();
		if (!pendingExact) {
			queuedPos.z = std::clamp(queuedPos.z, marker.z - 16.0f, marker.z + 48.0f);
		} else if (a_portal.cell && !a_portal.cell->IsInteriorCell()) {
			// Walking out of a room into its merged copy: the place is inside the house's shell,
			// solid until the room is merged and the passage opened after the teleport. Sent there,
			// the engine looked for a free place for 1.2 s and put the player on the ground under
			// the house. They go to the door's marker, and are moved once the room is there.
			exactArrival = queuedPos + RE::NiPoint3{ 0.0f, 0.0f, 4.0f };
			queuedPos = marker;
		}
		auto* from = RE::PlayerCharacter::GetSingleton()->GetParentCell();
		leftExterior = from && !from->IsInteriorCell();
		tripTo = a_portal.cell;
		gateSide = leftExterior && tripTo && !tripTo->IsInteriorCell() && door->GetParentCell() && !door->GetParentCell()->IsInteriorCell() ?
		               door->GetParentCell() :
		               nullptr;
		arrival = Arrival{ mapping.toLinked * mapping.sourceCenter, inwardInside, Clock::now(), a_portal.linkedDoor, a_limitCamera, pendingCameraFloor,
			mapping.halfDepth + kPlayerRadius, mapping.halfWidth, mapping.halfHeight };
		// Not through a city gate: the place carried to is inside the far gate's thick collision,
		// which isn't a doorway's to open.
		settleMapped = !pendingExact && !(leftExterior && a_portal.cell && !a_portal.cell->IsInteriorCell());
		queuedAngle = { player->GetAngleX(), 0.0f, player->GetAngleZ() + mapping.yawDelta };
		arrivalYaw = queuedAngle.z;
		Note(std::format("teleport queued: ({:.0f},{:.0f},{:.0f}) yaw {:.1f} instead of marker ({:.0f},{:.0f},{:.0f})", queuedPos.x,
			queuedPos.y, queuedPos.z, RE::rad_to_deg(queuedAngle.z), marker.x, marker.y, marker.z));
		return true;
	}

	bool seamlessTeleport = false;  // true while ID 40438 carries out a teleport we queued

	// ID 40438 + 0x927: after a door teleport it asks BGSSaveLoadManager (ID 35769) for the
	// "autosave on travel". Saving stalls the next frames, which in a doorway you just walk
	// through is a stutter; trips with a loading screen still save.
	struct TravelAutosaveHook
	{
		static void Thunk(void* a_manager, std::uint32_t a_flags)
		{
			if (seamlessTeleport) {
				Note("autosave for this trip skipped");
				return;
			}
			func(a_manager, a_flags);
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	// Diagnostics: each part of the stutter can be put back to compare (travel_options).
	bool skipLoadWait = true;
	bool keepStreet = true;  // see RemoteCell::keepGridOnEntry
	bool keepGate = true;    // see RemoteCell::keepGateSide
	bool moveLights = true;  // see RemoteCell::TakeStreetLights
	bool skipLoadScreenClose = true;

	// ID 40438 + 0x8B2: after a door teleport, waits until the task pool (*ID 411121, ID 75708)
	// has finished every queued load, i.e. the new space is complete before the loading screen
	// goes away. Going outside that was ~470 ms of a ~610 ms stall. Seamless, the remaining
	// references stream in over the next frames like they do while walking around outdoors.
	struct WaitForLoadsHook
	{
		static std::uint64_t Thunk(void* a_taskPool, std::uint32_t a_level)
		{
			if (seamlessTeleport && skipLoadWait) {
				Note("waiting for queued loads skipped");
				return 0;
			}
			return func(a_taskPool, a_level);
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	// The change into an exterior (ID 13317) sets the worldspace up anew when the game's grid isn't
	// set up yet (the first trip outdoors after loading a save made indoors), and then waits for
	// the task pool twice (+0x4A0, +0x4D5), until the whole grid around the player has loaded: the
	// first walk out took 1.2 to 1.4 s, a frozen frame. The cells around the door are attached
	// already (handed over from the doorway's view, RemoteCell::Release); the rest streams in over
	// the next frames, as in the trips after it.
	struct GridLoadWaitHook
	{
		static std::uint64_t Thunk(void* a_taskPool, std::uint32_t a_level)
		{
			if (seamlessTeleport && skipLoadWait && !Portal::RemoteCell::HandedOver().empty()) {
				Note("waiting for the outdoor grid to load skipped");
				return 0;
			}
			return func(a_taskPool, a_level);
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	// The change into an interior (TES::SetCurrentCell) waits for the task pool as well (+0x6CB,
	// +0x700). It used to find nothing queued: detaching the street's cells cancelled their loads.
	// With the street kept attached (RemoteCell::keepGridOnEntry) what is still streaming in out
	// there goes on, and the wait for it was 66 ms of walking into Belethor's. The room walked into
	// has been on screen behind its door: nothing of it is waited for.
	struct InteriorLoadWaitHook
	{
		static std::uint64_t Thunk(void* a_taskPool, std::uint32_t a_level)
		{
			if (seamlessTeleport && skipLoadWait && Portal::RemoteCell::keepGridOnEntry) {
				Note("waiting for the street's loads skipped");
				return 0;
			}
			return func(a_taskPool, a_level);
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	// Both changes of space end by waiting until every queued pathing request is done (ID 13317 +
	// 0x781, TES::SetCurrentCell + 0x7E5: ID 30451 on ID 400442, which sleeps until the pathing
	// thread has caught up, ID 91402). Usually nothing; with a market's people asking for paths,
	// 45 to 180 ms of walking out of Belethor's, four trips in eight. The requests are finished a
	// moment later as in any other frame; nothing a seamless trip changes makes them wrong (no
	// cell, and so no navmesh, is attached or detached by it).
	struct PathingWaitHook
	{
		static void Thunk(void* a_pathing)
		{
			if (seamlessTeleport && skipLoadWait) {
				Note("waiting for the pathing requests skipped");
				return;
			}
			func(a_pathing);
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	// ID 40438 + 0x952: closes the loading screen (ID 13363 with "show" false), which ends with
	// two Sleep(30) calls, 60 ms of every trip. With the loading screen never shown (ID 400337
	// makes the "show" call return straight away) there is nothing to close.
	struct CloseLoadScreenHook
	{
		static bool Thunk(bool a_show, void* a_arg2, bool a_arg3, bool a_arg4)
		{
			if (seamlessTeleport && skipLoadScreenClose && !a_show && !*loadScreenUp) {
				Note("closing the loading screen skipped");
				return false;
			}
			return func(a_show, a_arg2, a_arg3, a_arg4);
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	// TES::SetCurrentCell (ID 13316) + 0x273: when no loading screen is up it draws one more frame
	// (Main::Draw, ID 36555) of the space being left, in the middle of the transition: ~15 ms and
	// a frame nobody should see (the next one is already drawn from the other side).
	bool skipExtraFrame = true;

	// The lights of the space walked into are queued on arrival, and the world scene's light update
	// takes each in with a cull of the scene for the shapes it lights (~0.27 ms a light): Understone
	// Keep's ~150 were ~40 ms of the teleport's frame. For a few frames after a seamless trip the
	// update takes the nearest ones first, a few per frame, and the rest wait in the queue.
	// Our light scenes too: the space walked out of is attached again in the frame of arrival, and
	// taking in its lights (Riften's jail ~175, Understone Keep's ~150) was 20-35 ms of it. Only
	// after a trip, when that space is behind the player: a room shown at its door while the player
	// looks at it takes its lights in at once, or they came on one after another in the doorway.
	constexpr int     kLightsPerUpdate = 32;
	constexpr int     kSpreadFrames = 30;
	int               spreadFrames = 0;
	bool              spreadLights = true;
	std::atomic<int>  lightsHeld = 0;  // diagnostics: held back in the last update

	template <class F>
	void UpdateLightsSpread(RE::ShadowSceneNode* a_scene, void* a_arg, F&& a_update, bool a_roomArrival = false)
	{
		const bool world = a_scene == RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0];
		if (!spreadLights || spreadFrames <= 0 || (!world && !Portal::LightScene::IsOurs(a_scene))) {
			a_update(a_scene, a_arg);
			return;
		}
		auto&                                   data = a_scene->GetRuntimeData();
		std::vector<RE::NiPointer<RE::BSLight>> held;
		std::unordered_set<const RE::BSLight*>  removing;
		std::size_t                            roomRefresh = 0;
		{
			RE::BSSpinLockGuard locker(data.lightQueueLock);
			auto&               queue = data.lightQueueAdd;
			const auto          before = data.unk190.size();
			Portal::LightScene::FilterArrivalLights(data, world && a_roomArrival);
			roomRefresh = data.unk190.size() - before;
			if (queue.size() > kLightsPerUpdate) {
				const auto at = RE::PlayerCharacter::GetSingleton()->GetPosition();
				// The arrival queues each light twice; the update takes in the first and, for the
				// second, walks the scene for the first's shapes again.
				std::vector<RE::NiPointer<RE::BSLight>> all;
				std::unordered_set<const RE::NiLight*>  queued;
				for (auto& light : queue) {
					if (!light || !light->light || queued.insert(light->light.get()).second) {
						all.push_back(light);
					}
				}
				const auto distance = [&](const RE::NiPointer<RE::BSLight>& a_light) {
					return a_light && a_light->light ? a_light->light->world.translate.GetSquaredDistance(at) : 0.0f;
				};
				std::ranges::stable_sort(all, {}, distance);
				queue.clear();
				for (std::size_t i = 0; i < all.size(); ++i) {
					if (i < kLightsPerUpdate) {
						queue.push_back(all[i]);
					} else {
						held.push_back(all[i]);
					}
				}
			}
			for (auto& light : data.lightQueueRemove) {
				removing.insert(light.get());
			}
		}
		lightsHeld = static_cast<int>(held.size());
		a_update(a_scene, a_arg);
		if (roomRefresh) {
			Note(std::format("{} interior light(s) refreshed against the room graph", roomRefresh));
		}
		if (!held.empty()) {
			RE::BSSpinLockGuard locker(data.lightQueueLock);
			for (auto& light : held) {
				// Removed meanwhile (the space left again): not taken in later.
				if (!removing.contains(light.get())) {
					data.lightQueueAdd.push_back(light);
				}
			}
		}
	}

	// In the teleport (ID 40744): the arrival's lights.
	struct TeleportLightsHook
	{
		static void Thunk(RE::ShadowSceneNode* a_scene, void* a_arg)
		{
			if (seamlessTeleport) {
				spreadFrames = kSpreadFrames;
			}
			const bool roomArrival = seamlessTeleport && moveLights && Portal::RemoteCell::keepInterior && tripTo && tripTo->IsInteriorCell();
			UpdateLightsSpread(a_scene, a_arg, [](RE::ShadowSceneNode* a_s, void* a_a) { func(a_s, a_a); }, roomArrival);
			if (lightsHeld > 0) {
				Note(std::format("{} light(s) left queued for the next frames", lightsHeld.load()));
			}
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	// Every frame (ID 106337, for each registered light scene).
	struct FrameLightsHook
	{
		static void Thunk(RE::ShadowSceneNode* a_scene, void* a_arg)
		{
			const bool        world = a_scene == RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0];
			if (world) {
				Portal::RemoteCell::RefreshStreetLights();
				Portal::LightScene::CheckRefreshQueue(a_scene);
			}
			UpdateLightsSpread(a_scene, a_arg, [](RE::ShadowSceneNode* a_s, void* a_a) { func(a_s, a_a); });
			if (world && spreadFrames > 0) {
				--spreadFrames;
			}
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	struct ExtraFrameHook
	{
		static void Thunk(void* a_main)
		{
			if (seamlessTeleport && skipExtraFrame) {
				Note("extra frame inside SetCurrentCell skipped");
				return;
			}
			func(a_main);
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

	// Hair and cloth simulated by SMP (hdtSMP64 / FSMP) keep their last positions for a few frames
	// after a teleport, drawn stretched from the old place to the new one. SMP resets its
	// simulation when the loading screen closes, which a seamless trip never shows; it is told
	// the same way, with the menu events alone.
	//
	// Only SMP's own listeners hear them: sent to all, other mods did their loading-screen work on
	// every trip (FasterTextures, seen in the exit's teleport frame).
	void ResetClothPhysics()
	{
		static const auto smp = []() -> std::pair<std::uintptr_t, std::uintptr_t> {
			auto* module = ::GetModuleHandleW(L"hdtsmp64.dll");
			if (!module) {
				return {};
			}
			const auto  base = reinterpret_cast<std::uintptr_t>(module);
			const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
			const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
			return { base, base + nt->OptionalHeader.SizeOfImage };
		}();
		auto* ui = RE::UI::GetSingleton();
		auto* source = ui ? ui->GetEventSource<RE::MenuOpenCloseEvent>() : nullptr;
		if (!source || !smp.first) {
			return;
		}
		const RE::MenuOpenCloseEvent opened{ RE::LoadingMenu::MENU_NAME, true };
		const RE::MenuOpenCloseEvent closed{ RE::LoadingMenu::MENU_NAME, false };
		RE::BSSpinLockGuard          locker(source->lock);
		for (auto* sink : source->sinks) {
			const auto vtable = sink ? *reinterpret_cast<const std::uintptr_t*>(sink) : 0;
			if (vtable >= smp.first && vtable < smp.second) {
				sink->ProcessEvent(&opened, source);
				sink->ProcessEvent(&closed, source);
			}
		}
	}

	// Main::Update (ID 36564) processes the player's queued teleport as its first step
	// (+0x6E: ID 40438).
	std::atomic<bool> arrivalFrame = false;  // the next frame drawn is the first in the new space

	// The trip queued for ID 40438 takes the player out of their space. One within the same interior
	// (TES::SetCurrentCell returns at once for it) or the same worldspace leaves what is held behind
	// doors alone, as walking there would. ID 40438 takes a queued worldspace over a queued interior,
	// and the place of a fast-travel marker from the marker itself.
	bool LeavesSpace(RE::PlayerCharacter* a_player)
	{
		const auto& queued = a_player->GetPlayerRuntimeData().queuedTargetLoc;
		auto*       here = a_player->GetParentCell();
		// coc from the main menu: the player is in no space yet, so nothing can be held behind a door.
		if (!here) {
			return false;
		}
		if (RE::TESObjectREFR::LookupByHandle(queued.fastTravelMarker)) {
			return true;
		}
		if (queued.world) {
			return here->IsInteriorCell() || here->GetRuntimeData().worldSpace != queued.world;
		}
		return queued.interior && queued.interior != here;
	}

	// Return the window scenes before Skyrim attaches the destination to the player.
	// A shop may be held by the street view even when there is no active portal.
	// Main::Update and CenterOnCell each retain their own original call.
	template <bool CenterOnCell>
	struct WindowTravelHook
	{
		static void Thunk(RE::PlayerCharacter* a_player)
		{
			if (a_player && a_player->GetPlayerRuntimeData().queuedTargetLoc.isValid && LeavesSpace(a_player)) {
				Portal::Manager::ReleaseAll("releasing window scenes before Skyrim travel", 3.0f);
			}
			func(a_player);
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};
	using ProcessTeleportHook = WindowTravelHook<false>;
	using CenterOnCellTeleportHook = WindowTravelHook<true>;


	void ForgetArrival()
	{
		std::scoped_lock guard(lock);
		resetOnLoad.store(false);
		Portal::RemoteCell::ForgetDeferredGrid();
		Portal::RemoteCell::ForgetScriptsToTell();
		SetArrivalDoorOpen(false);
		arrival.reset();
		pending.reset();
		pendingSet = false;
		exactArrival.reset();
		mappedPlace.reset();
		settleMapped = false;
	}

	// Every trip of the game's own shows its loading screen; a seamless one never does (skipLoadScreen).
	struct LoadingScreenSink : RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (a_event->menuName == RE::SleepWaitMenu::MENU_NAME) {
				Portal::timeSkip.Menu(a_event->opening);
			} else if (a_event->opening && a_event->menuName == RE::LoadingMenu::MENU_NAME) {
				// The loading thread owns the menu event lock, and the thread
				// doing the teleport can be waiting for it. Only signal here.
				resetOnLoad.store(true);
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	struct EndOfFrameHook
	{
		static void Thunk()
		{
			func();
			if (FrameHooks::loadingSave.load()) {
				Portal::windowFrame.Begin();
			} else {
				auto* player = RE::PlayerCharacter::GetSingleton();
				auto* here = player ? player->GetParentCell() : nullptr;
				auto* ui = RE::UI::GetSingleton();
				const bool travelling = !player || player->GetPlayerRuntimeData().queuedTargetLoc.isValid ||
				                        (ui && ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME));
				const auto cell = here && here->IsAttached() ? here->GetFormID() : 0;
				if (Portal::windowFrame.Consume(cell, !ui || ui->GameIsPaused(), travelling)) {
					Portal::RemoteCell::StepAtEndOfFrame();
				}
			}
		}
		static inline REL::Relocation<decltype(Thunk)> func;
	};

}

namespace Portal::Travel
{
	void Install()
	{
		// The engine's teleport (ID 40438) reads its queue at +0x650 and the valid flag at +0x692 (SE:
		// +0x640, +0x682, and so does AE before 1.6.629; AE before 1.7.99: +0x648, +0x68A);
		// CommonLib's layout must agree, or Begin writes elsewhere.
		auto* player = RE::PlayerCharacter::GetSingleton();
		SEAMLESS_ASSERT(reinterpret_cast<std::uintptr_t>(&player->GetPlayerRuntimeData().queuedTargetLoc.isValid) - reinterpret_cast<std::uintptr_t>(player) == Hooks::Offset<std::uintptr_t>(0x682, 0x682, 0x68A, 0x692));
		REL::Relocation<std::uintptr_t> site{ REL::RelocationID(35565, 36564), REL::Relocate(0x53, 0x6E) };
		Hooks::RequireCall(site.address(), REL::RelocationID(39366, 40438), "travel: teleport");
		REL::Relocation<std::uintptr_t> centerOnCell{ REL::RelocationID(39365, 40437), Hooks::Offset(0x26A, 0x26A, 0x26A, 0x270) };
		Hooks::RequireCall(centerOnCell.address(), REL::RelocationID(39366, 40438), "travel: teleport of coc");
		// AE 1.6 has two layouts for Main::Update. Its code and the player
		// struct changed in different releases. Check the actual callee first.
		const REL::RelocationID kMainUpdate(35565, 36564), kFrameEnd(34554, 35409);
		const auto frameOffset = [&] {
			if (!REL::Module::IsAE()) {
				return 0x5E8;
			}
			const auto version = REL::Module::get().version();
			if (version >= SKSE::RUNTIME_SSE_1_7_99) {
				return 0xABF;
			}
			const int preferred = version < SKSE::RUNTIME_SSE_1_6_1130 ? 0xAA8 : 0xAAD;
			const int other = preferred == 0xAA8 ? 0xAAD : 0xAA8;
			if (!Hooks::DirectCall(kMainUpdate.address() + preferred, kFrameEnd) &&
			    Hooks::DirectCall(kMainUpdate.address() + other, kFrameEnd)) {
				return other;
			}
			return preferred;
		}();
		REL::Relocation<std::uintptr_t> endOfFrame{ kMainUpdate, frameOffset };
		static LoadingScreenSink loadingScreen;
		RE::UI::GetSingleton()->AddEventSink<RE::MenuOpenCloseEvent>(&loadingScreen);
		Hooks::RequireCall(endOfFrame.address(), kFrameEnd, "windows: remote physics after the frame jobs");
		Hooks::Call(SKSE::GetTrampoline(), site.address(), ProcessTeleportHook::Thunk, ProcessTeleportHook::func);
		Hooks::Call(SKSE::GetTrampoline(), centerOnCell.address(), CenterOnCellTeleportHook::Thunk, CenterOnCellTeleportHook::func);
		Hooks::Call(SKSE::GetTrampoline(), endOfFrame.address(), EndOfFrameHook::Thunk, EndOfFrameHook::func);
		logger::info("windows: pre-travel scene release and end-of-frame physics installed");
	}

	bool ArrivalFramePending()
	{
		return arrivalFrame.load();
	}

	bool CrossingPending()
	{
		return pendingSet.load();
	}

	bool ConsumeArrivalFrame()
	{
		return arrivalFrame.exchange(false);
	}

	RE::FormID ArrivalDoor()
	{
		std::scoped_lock guard(lock);
		return arrival ? arrival->door : 0;
	}

	json SetOptions(const json& a_options)
	{
		skipLoadWait = a_options.value("skipLoadWait", skipLoadWait);
		skipLoadScreenClose = a_options.value("skipLoadScreenClose", skipLoadScreenClose);
		skipExtraFrame = a_options.value("skipExtraFrame", skipExtraFrame);
		spreadLights = a_options.value("spreadLights", spreadLights);
		keepStreet = a_options.value("keepStreet", keepStreet);
		keepGate = a_options.value("keepGate", keepGate);
		Portal::RemoteCell::keepInterior = a_options.value("keepInterior", Portal::RemoteCell::keepInterior);
		Portal::moveBodies = a_options.value("moveBodies", Portal::moveBodies);
		Portal::skipAttached = a_options.value("skipAttached", Portal::skipAttached);
		moveLights = a_options.value("moveLights", moveLights);
		Portal::CullingProcess::SetFast(a_options.value("fastCulling", Portal::CullingProcess::Fast()));
		Portal::RemoteCell::deferGrid = a_options.value("deferGrid", Portal::RemoteCell::deferGrid);
		Portal::RemoteCell::moveLights = moveLights;
		return { { "skipLoadWait", skipLoadWait }, { "skipLoadScreenClose", skipLoadScreenClose }, { "skipExtraFrame", skipExtraFrame },
			{ "spreadLights", spreadLights }, { "keepStreet", keepStreet }, { "keepGate", keepGate }, { "moveLights", moveLights }, { "keepInterior", Portal::RemoteCell::keepInterior }, { "moveBodies", Portal::moveBodies },
			{ "skipAttached", Portal::skipAttached }, { "fastCulling", Portal::CullingProcess::Fast() }, { "deferGrid", Portal::RemoteCell::deferGrid } };
	}

	void ThroughDoorTo(RE::TESObjectREFR* a_door, const RE::NiPoint3& a_position, float a_yaw)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* link = a_door ? a_door->extraList.GetByType<RE::ExtraTeleport>() : nullptr;
		auto linked = link && link->teleportData ? link->teleportData->linkedDoor.get() : nullptr;
		auto* back = linked ? linked->extraList.GetByType<RE::ExtraTeleport>() : nullptr;
		const bool reciprocal = back && back->teleportData && back->teleportData->linkedDoor.get().get() == a_door;
		auto* room = linked ? linked->GetParentCell() : nullptr;
		if (!player || !linked || linked->IsDeleted() || linked->IsDisabled() ||
		    !ActorScope::ValidPosition(a_position) || !std::isfinite(a_yaw) ||
		    !RoomRecord::MatchesDoor(reciprocal, room && room->IsInteriorCell(),
		        player->GetPosition().GetDistance(a_door->GetPosition()), a_position.GetDistance(linked->GetPosition())) ||
		    !QueueDoor(a_door)) {
			logger::warn("travel: saved doorway unavailable, retaining the game location");
			return;
		}
		auto& queued = player->GetPlayerRuntimeData().queuedTargetLoc;
		if (queued.world || queued.interior != room) {
			logger::warn("travel: saved doorway redirected, keeping the engine destination");
			return;
		}
		queued.location = a_position;
		queued.angle = { 0.0f, 0.0f, a_yaw };
		logger::info("travel: after loading, through door {:08X} to ({:.0f},{:.0f},{:.0f})", a_door->GetFormID(), a_position.x, a_position.y, a_position.z);
	}

	void ThroughDoor(RE::TESObjectREFR* a_door)
	{
		if (!QueueDoor(a_door)) {
			logger::warn("travel: door trip unavailable or already pending");
		}
	}

	void Request(const Manager::Active& a_portal, bool a_limitCamera, float a_cameraFloor, bool a_exact)
	{
		std::scoped_lock guard(lock);
		if (resetOnLoad.load()) {
			ForgetArrival();
		}
		pending = a_portal;
		pendingSet = true;
		pendingLimitsCamera = a_limitCamera;
		pendingCameraFloor = a_cameraFloor;
		pendingExact = a_exact;
	}

	void Update()
	{
		std::scoped_lock guard(lock);
		if (resetOnLoad.load()) {
			ForgetArrival();
		}
		Portal::RemoteCell::AttachDeferredGrid(false);
		Portal::RemoteCell::TellScriptsPending();
		if (purgeDeadline && (!LoadsPending() || Clock::now() >= *purgeDeadline)) {
			const bool timedOut = Clock::now() >= *purgeDeadline;
			purgeDeadline.reset();
			RE::TES::GetSingleton()->PurgeBufferedCells();
			Portal::Manager::EndHoldoff();
			Note(std::format("cells of the worldspace left purged{}", timedOut ? " (loads still pending)" : ""));
		}
		if (!trace.running) {
			return;
		}
		const auto now = Clock::now();
		const auto frameMs = Ms(now - trace.lastFrame);
		trace.lastFrame = now;
		++trace.frames;
		trace.worstFrameMs = std::max(trace.worstFrameMs, frameMs);
		auto*      player = RE::PlayerCharacter::GetSingleton();
		auto*      cell = player->GetParentCell();
		const auto menus = OpenMenus();
		if (frameMs > 40.0 || *loadScreenUp || !menus.empty()) {
			Note(std::format("frame {} took {:.1f} ms, load screen flag {}, menus: {}", trace.frames, frameMs, *loadScreenUp, menus));
		}
		if (trace.arrivedMs < 0.0 && cell && cell->GetFormID() != trace.fromCell) {
			trace.arrivedMs = Ms(now - trace.start);
			const auto pos = player->GetPosition();
			Note(std::format("arrived in {} at ({:.0f},{:.0f},{:.0f}) yaw {:.1f}", Probe::DescribeCell(cell), pos.x, pos.y, pos.z, RE::rad_to_deg(player->GetAngleZ())));
		}
		if (Ms(now - trace.start) > 3000.0) {
			trace.running = false;
			lastResult = {
				{ "door", std::format("{:08X}", trace.door) },
				{ "arrivedMs", trace.arrivedMs },
				{ "frames", trace.frames },
				{ "worstFrameMs", trace.worstFrameMs },
				{ "events", trace.events },
			};
			Note(std::format("trace done: arrived after {:.1f} ms, worst frame {:.1f} ms", trace.arrivedMs, trace.worstFrameMs));
		}
	}

	std::optional<float> CameraLimit()
	{
		std::scoped_lock guard(lock);
		if (!arrival) {
			return std::nullopt;
		}
		auto*       player = RE::PlayerCharacter::GetSingleton();
		const auto  offset = player->GetPosition() - arrival->center;
		const float depth = offset.x * arrival->inward.x + offset.y * arrival->inward.y;  // > 0: inside
		if (depth > 400.0f || Clock::now() - arrival->at > std::chrono::seconds(20)) {
			SetArrivalDoorOpen(false);
			arrival.reset();
			return std::nullopt;
		}
		// Out of the door's way, or turning back to it, the player gets its collision back, and the
		// door is drawn again. Walkable until the portal back through it was ready (up to seconds
		// outdoors, where the view back waits for the purge), the player could turn round and walk
		// back through: past a city gate into the street worldspace's low-detail copy of the city,
		// left there with no crossing back. Hidden as long, a door walked out of stood open with no
		// leaves in it. Turning back while still touching it, the player is pushed out of it on the
		// side they stand on, the one they came out on.
		if (arrivalDoor.door) {
			if (!arrival->firstDepth) {
				arrival->firstDepth = depth;  // the hold begins with the teleport, not with the request
			}
			constexpr float kTurnedBack = 4.0f;
			if (depth >= arrival->clear || depth < *arrival->firstDepth - kTurnedBack) {
				SetArrivalDoorOpen(false);
			}
		}
		// Once the portal back out through it is ready (drawn or merged), the door is held swung
		// open by the portal: hidden on top of that, the room's doorway had no door at all from
		// inside for as long as the player stayed near it.
		if (arrivalDoor.door) {
			if (const auto ready = Portal::Manager::ReadyPortal(); ready && ready->sourceDoor == arrival->door) {
				SetArrivalDoorOpen(false);
			}
		}
		if (!arrival->limitCamera) {
			return std::nullopt;
		}
		// Let out again as the player walks away from the doorway (see PortalManager's pull-in).
		// Only until the doorway behind is shown again: from then on the portal's own camera stop
		// (CameraLimit::SetPlane) keeps the camera on this side of it, or, merged, the camera
		// collides with the space behind (CameraLimit::SetMergedRoom). Held by depth alone, the
		// camera stayed at the player's head in a small room for as long as they stood near the
		// door (up to 20 s, then jumped out); it is let out at a steady pace instead.
		const float held = std::max(arrival->cameraFloor, depth - kArrivalStep);
		if (!arrival->released && Portal::Manager::ReadyPortal()) {
			arrival->released = Clock::now();
		}
		if (!arrival->released) {
			return held;
		}
		constexpr float kLetOutPerSecond = 500.0f;
		const float     let = held + kLetOutPerSecond * std::chrono::duration<float>(Clock::now() - *arrival->released).count();
		if (let > 1000.0f) {
			arrival->limitCamera = false;
			return std::nullopt;
		}
		return let;
	}

	void ForgetTrip()
	{
		std::scoped_lock guard(lock);
		// A reload can interrupt a door between queuing the teleport and
		// the engine consuming it. Only undo our own suppression.
		if (arrivalYaw || seamlessTeleport) *skipLoadScreen = false;
		arrivalFrame.store(false);
		ForgetArrival();
		arrivalYaw.reset();
		tripTo = nullptr;
		gateSide = nullptr;
		seamlessTeleport = false;
		spreadFrames = 0;
		lightsHeld = 0;
		trace.running = false;
		// The cells it was to purge are gone with the game they were loaded in; left to run, it
		// ended the holdoff that keeps the loaded game's first frames free of attaches.
		purgeDeadline.reset();
	}

	json Status()
	{
		std::scoped_lock guard(lock);
		return { { "running", trace.running }, { "pending", pending.has_value() }, { "last", lastResult } };
	}
}
