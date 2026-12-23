// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Portal/ArrivalPolicy.h"
#include "Portal/ActorScope.h"
#include "Portal/RemoteCell.h"
#include "Portal/TimeSkip.h"
#include "FrameHooks.h"
#include <RE/P/Pathing.h>
#include <RE/F/FindTriangleForLocationFilterCheckDeltaZ.h>
#include <RE/B/BSPathingLocation.h>
#include <RE/B/BSNavmeshInfoMap.h>

namespace Portal
{
	// Main thread only. Skyrim can keep both AI processes running through
	// a native load door while we hold a window open. A new parent cell
	// doesn't by itself mean the pathfinder has left the old room.
	class ArrivalPath
	{
		using Side = ArrivalPolicy::Side;
		using Cache = ArrivalPolicy::Cache;
		struct Arrival
		{
			Side origin;
			RE::FormID sourceCell;
			RE::NiPoint3 sourcePosition;
			Cache source;
			RE::NiPoint3 at;
			float seconds{};
			float retry{};
			unsigned attempts{};
			ArrivalPolicy::Departure departure{};
			ArrivalPolicy::Blocked blocked{};
			float still{};
			bool lostAtExit{};
			bool sameBlock{};
			bool walkedOut{};
		};
		struct Seen
		{
			Side side;
			RE::FormID actualCell;
			RE::NiPoint3 position;
			Cache cache;
			std::uintptr_t process{};
			std::optional<Arrival> arriving;
			Cache indoor{};
			ArrivalPolicy::Blocked follow{};
			float offMesh{};
		};
		using History = std::unordered_map<std::uint32_t, Seen>;
		History last, next;
		ActorPolicy::Space playerSpace{};
		float clock{};
		std::chrono::steady_clock::time_point lastTick{};

		static Cache Read(const RE::HighProcessData& high)
		{
			// CommonLib names these fields unk*. Compare the two identity
			// tokens and low triangle word only, never follow a cached pointer.
			static_assert(offsetof(RE::HighProcessData, unk1C0) - offsetof(RE::HighProcessData, unk1A0) ==
			              offsetof(RE::BSPathingLocation, pathingCell));
			static_assert(offsetof(RE::HighProcessData, unk1C8) - offsetof(RE::HighProcessData, unk1A0) ==
			              offsetof(RE::BSPathingLocation, triangle));
			return { high.unk1C0, high.unk1B0, static_cast<std::uint16_t>(high.unk1C8) };
		}

		static bool CanResume(RE::Actor* actor, RE::TESObjectCELL* cell)
		{
			auto* body = actor->GetCharController();
			return body && body->gravity > 0.f && body->fallTime <= 0.f && body->GetHavokWorld() &&
			       body->GetHavokWorld() == cell->GetbhkWorld() && !actor->IsDead() && actor->IsAIEnabled() &&
			       !actor->IsInRagdollState() && !actor->IsOnMount() && !actor->IsInCombat() &&
			       !actor->IsInKillMove() && !actor->GetCurrentScene() &&
			       actor->AsActorState()->GetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal &&
			       actor->AsActorState()->GetKnockState() == RE::KNOCK_STATE_ENUM::kNormal;
		}

		static ArrivalPolicy::Departure Route(RE::Actor* actor, RE::TESObjectCELL* cell)
		{
			auto* package = actor->GetCurrentPackage();
			return { cell->GetFormID(), package ? package->GetFormID() : 0,
				reinterpret_cast<std::uintptr_t>(actor->GetCharController()) };
		}

		static bool Source(const Arrival& old, RE::BSTSmartPointer<RE::BSPathingCell>& source)
		{
			auto* mgr = RE::Pathing::GetSingleton();
			auto* from = RE::TESForm::LookupByID<RE::TESObjectCELL>(old.sourceCell);
			return mgr && from && from->IsAttached() && ActorScope::SpaceOf(from) == old.origin.space &&
			       mgr->GetPathingCell(old.sourcePosition, from, from->GetRuntimeData().worldSpace, source) &&
			       source && reinterpret_cast<std::uintptr_t>(source.get()) == old.source.cell && source->QLoaded();
		}

		static ArrivalPolicy::Blocked Obstruction(RE::Actor* actor, bool allowFollow = false)
		{
			auto* process = actor->GetActorRuntimeData().currentProcess;
			auto* pc = RE::PlayerCharacter::GetSingleton();
			if (!actor->IsPlayerTeammate() || !pc || pc->HasActorDoingCommand() || !process || !process->InHighProcess() ||
			    !process->middleHigh || process->IsInCommandState()) return {};
			auto& base = process->currentPackage;
			auto& once = process->middleHigh->runOncePackage;
			auto* task = base.package;
			auto* block = once.package;
			// Vanilla DialogueFollower uses a generic package. Other direct
			// follow packages must target the player too.
			if (!task || (!block && !allowFollow) ||
			    (block && (!block->IsDynamicForm() || block->packData.packType.get() != RE::PACKAGE_TYPE::kMovementBlocked)) ||
			    (task->GetFormID() != 0x5C84B && task->packData.packType.get() != RE::PACKAGE_TYPE::kFollow) ||
			    base.target.get().get() != pc || once.target.get() ||
			    actor->AsActorValueOwner()->GetActorValue(RE::ActorValue::kWaitingForPlayer) != 0.f) return {};
			return { task->GetFormID(), block ? block->GetFormID() : 0, reinterpret_cast<std::uintptr_t>(actor->GetCharController()) };
		}

		static void ResumeFollow(RE::Actor* actor, RE::TESObjectCELL* cell, RE::PlayerCharacter* player,
		    ArrivalPolicy::Blocked block)
		{
			actor->EndInterruptPackage(false);
			auto* resumed = actor->GetActorRuntimeData().currentProcess;
			if (resumed && resumed->InHighProcess() && resumed->middleHigh &&
			    !resumed->middleHigh->runOncePackage.package && resumed->currentPackage.package &&
			    resumed->currentPackage.package->GetFormID() == block.task &&
			    resumed->currentPackage.target.get().get() == player && !resumed->IsInCommandState() &&
			    actor->GetParentCell() == cell && actor->IsPlayerTeammate() && CanResume(actor, cell)) {
				resumed->middleHigh->forceNextUpdate = true;
				actor->EvaluatePackage(true, false);
			}
		}


		// Match Skyrim's actual exit. A second door may serve the same room.
		static bool OpenLanding(const Arrival& old, RE::TESObjectCELL* cell)
		{
			RE::BSTSmartPointer<RE::BSPathingCell> source;
			if (!Source(old, source)) return false;
			auto* room = RE::TESForm::LookupByID<RE::TESObjectCELL>(old.sourceCell);
			if (!room || !room->IsInteriorCell()) return false;
			RE::TESObjectREFR* exit = nullptr;
			unsigned count = 0;
			room->ForEachReference([&](RE::TESObjectREFR* door) {
				auto* base = door ? door->GetBaseObject() : nullptr;
				if (base && base->Is(RE::FormType::Door) && !door->IsDeleted() && !door->IsDisabled()) {
					auto* extra = door->extraList.GetByType<RE::ExtraTeleport>();
					if (extra && extra->teleportData && extra->teleportData->position.GetDistance(old.at) <= 96.f) {
						exit = door;
						++count;
					}
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			if (count != 1 || !exit || exit->GetParentCell() != room || exit->IsLocked() || exit->IsActivationBlocked()) return false;
			auto* data = exit->extraList.GetByType<RE::ExtraTeleport>();
			if (!data || !data->teleportData) return false;
			auto link = data->teleportData->linkedDoor.get();
			if (!link || link->IsLocked() || link->IsActivationBlocked() || link->IsDisabled() || link->IsDeleted() ||
			    !link->GetParentCell() || !link->GetParentCell()->IsAttached() ||
			    ActorScope::SpaceOf(link->GetParentCell()) != ActorScope::SpaceOf(cell)) return false;
			auto* back = link->extraList.GetByType<RE::ExtraTeleport>();
			return back && back->teleportData && back->teleportData->linkedDoor.get().get() == exit;
		}

		// The game has already moved the actor. Only the path origin needs
		// repair. Keep the live position, package, gravity and controller.
		static bool Refresh(RE::Actor* actor, RE::TESObjectCELL* cell, const Arrival& old, std::uintptr_t expectedProcess, bool stranded = false)
		{
			auto* mgr = RE::Pathing::GetSingleton();
			RE::BSTSmartPointer<RE::BSPathingCell> source, path;
			const auto at = actor->GetPosition();
			if (!mgr || (!old.departure && !Source(old, source)) ||
			    !mgr->GetPathingCell(at, cell, cell->GetRuntimeData().worldSpace, path) ||
			    !path || reinterpret_cast<std::uintptr_t>(path.get()) == old.source.cell || !path->QLoaded()) return false;

			RE::BSPathingLocation loc{ at, path };
			RE::FindTriangleForLocationFilterCheckDeltaZ floor;
			floor.maxDistAbove = 48.f;
			floor.maxDistBelow = stranded ? 96.f : 48.f;
			const bool resolved = loc.ResolveToClosestNavmeshAndTriangle(floor);
			if (!resolved || !loc.navMeshInfo || loc.triangle == 0xffff ||
			    loc.navMeshInfoArray || loc.pathingCell.get() != path.get() ||
			    reinterpret_cast<std::uintptr_t>(loc.navMeshInfo) == old.source.mesh) return false;
			// Resolve against the actual floor and its cell. Exterior pathing
			// wrappers can differ even for the same navigation mesh.
			auto* mesh = RE::TESForm::LookupByID<RE::NavMesh>(loc.navMeshInfo->navMeshID);
			auto* owner = mesh ? mesh->GetSaveParentCell() : nullptr;
			if (owner != cell || loc.triangle >= mesh->triangles.size()) return false;

			// The high process's cached BSPathingLocation isn't named in
			// CommonLib. Verify its layout and both live owners before use.
			static_assert(offsetof(RE::HighProcessData, unk1B0) - offsetof(RE::HighProcessData, unk1A0) ==
			              offsetof(RE::BSPathingLocation, navMeshInfo));
			static_assert(offsetof(RE::HighProcessData, unk1B8) - offsetof(RE::HighProcessData, unk1A0) ==
			              offsetof(RE::BSPathingLocation, navMeshInfoArray));
			auto* process = actor->GetActorRuntimeData().currentProcess;
			if (!process || !process->InHighProcess() || (!stranded && !actor->IsPathing()) || !CanResume(actor, cell)) return false;
			auto* high = actor->GetHighProcess();
			if (!high || reinterpret_cast<std::uintptr_t>(high) != expectedProcess ||
			    (old.departure && Route(actor, cell) != old.departure) ||
			    actor->GetParentCell() != cell || !cell->IsAttached() || high->unk1B8 ||
			    actor->GetPosition().GetDistance(at) > 1.f ||
			    high->unk1C0 != old.source.cell || high->unk1B0 != old.source.mesh) return false;
			// A blocked follower keeps a valid triangle in the *previous* room.
			// Resolve its street origin before unblocking or the follow task can
			// request another trip through the door using interior coordinates.
			if (stranded) {
				if (!old.blocked || old.departure || cell->IsInteriorCell() ||
				    !old.origin.space.room || Obstruction(actor) != old.blocked ||
				    actor->IsMoving() || actor->IsPathing() ||
				    !ArrivalPolicy::RetainedOrigin(old.source, Read(*high), old.lostAtExit) ||
				    (high->unk1C8 & (old.lostAtExit ? 0xfe0000 : 0xff0000)) != 0) {
					logger::info("portal: follower origin changed, path flags {:06X}", high->unk1C8 & 0xffffff);
					return false;
				}
			} else if ((high->unk1C8 & 0xffffff) != 0x01ffff || !(high->unk1A0.GetDistance(at) < 8.f)) return false;
			auto& cache = *reinterpret_cast<RE::BSPathingLocation*>(std::addressof(high->unk1A0));
			// Retire verified the old pathing cell while the shop was live.
			// Hold the actor's still-owned reference through the swap. Never
			// query a detached cell or follow the old mesh pointer.
			if (old.departure) source = cache.pathingCell;
			if (source.get() != cache.pathingCell.get()) return false;
			if (stranded) cache.location = at;
			cache.pathingCell = path;
			cache.navMeshInfo = loc.navMeshInfo;
			cache.triangle = loc.triangle;
			logger::info("portal: repaired door path {:08X} in cell {:08X} on {:08X}/{} after {:.2f}s",
			    actor->GetFormID(), cell->GetFormID(), loc.navMeshInfo->navMeshID, loc.triangle, old.seconds);
			return true;
		}

	public:
		void Clear()
		{
			last.clear();
			next.clear();
			clock = 0.f;
			playerSpace = {};
		}

		// Observe a transfer even if the shop closes between two samples.
		// Do this before detaching a healthy view, on the main thread only.
		// No scene, mesh or controller is retained by the observer.
		void Retire(const RemoteCell& view)
		{
			if (last.empty() || !playerSpace.world || FrameHooks::loadingSave.load() || timeSkip.Suspended() ||
			    std::chrono::steady_clock::now() - lastTick > std::chrono::milliseconds(500) ||
			    !view.Cell() || !view.Cell()->IsInteriorCell() || !view.Cell()->IsAttached() ||
			    view.Paused() || !view.FullyLoaded() || !view.Healthy()) return;
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* lists = RE::ProcessLists::GetSingleton();
			if (!player || !lists || player->GetPlayerRuntimeData().queuedTargetLoc.isValid ||
			    ActorScope::SpaceOf(player->GetParentCell()) != playerSpace) return;
			const Side origin{ ActorScope::SpaceOf(view.Cell()), view.Generation() };
			const Side local{ playerSpace, 0 };
			for (auto handle : lists->highActorHandles) {
				const auto found = last.find(handle.native_handle());
				if (found == last.end()) continue;
				auto& seen = found->second;
				if (seen.side != origin && (seen.side != local || !seen.arriving || seen.arriving->origin != origin)) continue;
				auto actor = handle.get();
				auto* cell = actor ? actor->GetParentCell() : nullptr;
				if (!ActorScope::Belongs(actor.get(), cell) || ActorScope::SpaceOf(cell) != playerSpace ||
				    !actor->Is3DLoaded() || !actor->IsPathing() || !CanResume(actor.get(), cell)) continue;
				auto* high = actor->GetHighProcess();
				if (!high || reinterpret_cast<std::uintptr_t>(high) != seen.process) continue;
				const auto pos = actor->GetPosition();
				auto arrival = seen.side == origin ?
				    Arrival{ origin, seen.actualCell, seen.position, seen.cache, pos } : *seen.arriving;
				const auto cache = Read(*high);
				if (arrival.sourceCell != origin.space.room || !ArrivalPolicy::StillSource(arrival.source, cache) ||
				    cache.mesh != arrival.source.mesh || !(pos.GetDistance(arrival.at) <= 24.f)) continue;
				RE::BSTSmartPointer<RE::BSPathingCell> source;
				const auto route = Route(actor.get(), cell);
				if (!ArrivalPolicy::CanRetire(origin, local, playerSpace, route, actor->IsPathing(), Source(arrival, source))) continue;
				arrival.departure = route;
				seen = { local, cell->GetFormID(), pos, cache, seen.process, arrival };
				logger::info("portal: watching street path {:08X} as room {:08X} retires", actor->GetFormID(), origin.space.room);
			}
		}

		void Update(float delta, RE::TESObjectCELL* here, const RemoteCell& primary,
		    const RemoteCell& street, const std::vector<RemoteCell>& rooms)
		{
			const auto space = ActorScope::SpaceOf(here);
			if (!space || !here->IsAttached() || FrameHooks::loadingSave.load() || timeSkip.Suspended() ||
			    !(delta > 0.f && delta < 0.5f)) return Clear();
			const auto tick = std::chrono::steady_clock::now();
			if (space != playerSpace || tick - lastTick > std::chrono::milliseconds(500)) Clear();
			lastTick = tick;
			playerSpace = space;
			clock += delta;
			if (clock < 0.125f) return;
			const float elapsed = std::exchange(clock, 0.f);

			std::vector<Side> sides;
			auto include = [&](const RemoteCell& view) {
				if (!view.Paused() && view.FullyLoaded() && view.Cell() && view.Cell()->IsAttached()) {
					sides.push_back({ ActorScope::SpaceOf(view.Cell()), view.Generation() });
				}
			};
			include(primary);
			include(street);
			for (const auto& room : rooms) include(room);
			auto* lists = RE::ProcessLists::GetSingleton();
			if (!lists || (sides.empty() && std::ranges::none_of(last, [](const auto& row) {
				return row.second.arriving && row.second.arriving->departure;
			}))) return Clear();
			const Side local{ space, 0 };
			auto active = [&](Side side) { return side == local || std::ranges::find(sides, side) != sides.end(); };

			next.clear();
			const auto& high = lists->highActorHandles;
			const std::vector<RE::ActorHandle> handles(high.begin(), high.end());
			for (auto handle : handles) {
				auto ptr = handle.get();
				auto* actor = ptr.get();
				auto* cell = actor ? actor->GetParentCell() : nullptr;
				if (!ActorScope::Belongs(actor, cell) || !actor->Is3DLoaded() || actor->IsDead()) continue;
				auto* process = actor->GetActorRuntimeData().currentProcess;
				auto* data = process && process->InHighProcess() ? actor->GetHighProcess() : nullptr;
				if (!data) continue;
				auto side = local;
				if (auto owner = ActorScope::SpaceOf(cell); owner != space) {
					const auto it = std::ranges::find(sides, owner, &Side::space);
					if (it == sides.end()) continue;
					side = *it;
				}
				const auto key = handle.native_handle();
				const auto [entry, inserted] = next.try_emplace(key);
				if (!inserted) continue;
				auto& now = entry->second;
				now.side = side;
				now.actualCell = cell->GetFormID();
				now.position = actor->GetPosition();
				now.cache = Read(*data);
				now.process = reinterpret_cast<std::uintptr_t>(data);
				const auto found = last.find(key);
				if (found == last.end()) continue;
				const auto& before = found->second;
				if (before.process != now.process) continue;
				const auto pos = actor->GetPosition();
				// Retain a valid origin briefly only for the same follower,
				// room, process, controller, task and navigation owner.
				if (side.space.room && space.world && actor->IsPlayerTeammate()) {
					now.follow = Obstruction(actor, true);
					if (now.cache.Valid() && now.follow.task) {
						now.indoor = now.cache;
					} else if (side == before.side && before.actualCell == now.actualCell &&
					           ArrivalPolicy::LostAtExit(before.indoor, now.cache, before.follow, now.follow,
					               before.offMesh + elapsed)) {
						now.indoor = before.indoor;
						now.offMesh = before.offMesh + elapsed;
					}
				}
				if (side != before.side) {
					const bool lost = side == local && space.world && before.side.space.room &&
					    !before.cache.Valid() && before.follow && Obstruction(actor) == before.follow &&
					    ArrivalPolicy::LostAtExit(before.indoor, now.cache, before.follow, before.follow,
					        before.offMesh + elapsed);
					const auto origin = lost ? before.indoor : before.cache;
					if (active(before.side) && ArrivalPolicy::Crossing(before.side, side, space) &&
					    ArrivalPolicy::StillSource(origin, now.cache)) {
						now.arriving = Arrival{ before.side, before.actualCell, before.position, origin, pos };
						now.arriving->lostAtExit = lost;
						if (side == local && space.world && before.side.space.room) {
							now.arriving->blocked = Obstruction(actor);
							now.arriving->sameBlock = before.follow && before.follow == now.arriving->blocked;
							if (now.arriving->blocked)
								logger::info("portal: blocked companion {:08X} landed from {:08X}", actor->GetFormID(), before.actualCell);
						}
					}
					continue;
				}
				if (!before.arriving) {
					continue;
				}
				auto arrival = *before.arriving;
				arrival.seconds += elapsed;
				if (arrival.departure) {
					const auto replaced = [&](const RemoteCell& view) {
						return view.Cell() && view.Cell()->GetFormID() == arrival.origin.space.room;
					};
					if (side != local || !ArrivalPolicy::Pending(arrival.departure, Route(actor, cell), arrival.seconds,
					        replaced(primary) || replaced(street) || std::ranges::any_of(rooms, replaced),
					        actor->IsPathing() && CanResume(actor, cell))) continue;
				} else if (!active(arrival.origin)) continue;
				if (arrival.lostAtExit && (!arrival.blocked || arrival.departure ||
				    !ArrivalPolicy::RetainedOrigin(arrival.source, now.cache, true))) continue;
				if (arrival.blocked && !arrival.departure) {
					const auto block = Obstruction(actor);
					const auto drift = pos.GetDistance(arrival.at);
					bool walking = false;
					const bool idle = !walking && !actor->IsMoving() && !actor->IsPathing() && CanResume(actor, cell);
					arrival.still = idle && pos.GetDistance(before.position) < 2.f ? arrival.still + elapsed : 0.f;
					if (block != arrival.blocked || arrival.seconds > 24.f || !(drift <= 128.f) || !ArrivalPolicy::StillSource(arrival.source, now.cache)) {
						logger::info("portal: companion {:08X} no longer blocked on the same landing ({:.1f}s, {:.1f} units)", actor->GetFormID(), arrival.seconds, drift);
						arrival.blocked = {};
					} else if (arrival.still < 1.f || arrival.seconds < arrival.retry ||
					           (!arrival.sameBlock && arrival.seconds < 3.f) ||
					           !ArrivalPolicy::CheckBlockDistance(actor->GetDistance(RE::PlayerCharacter::GetSingleton()), arrival.walkedOut && arrival.sameBlock)) {
						now.arriving = arrival;
						continue;
					} else {
						// A one-shot release of the engine's temporary movement
						// block. Never move the actor or replace a follow package.
						auto* player = RE::PlayerCharacter::GetSingleton();
						if (player && !player->GetPlayerRuntimeData().queuedTargetLoc.isValid &&
						    ArrivalPolicy::Stranded(arrival.blocked, block, arrival.source, now.cache, arrival.seconds,
						        drift, actor->GetDistance(player), idle, arrival.lostAtExit, arrival.sameBlock, arrival.walkedOut) &&
						    OpenLanding(arrival, cell) && Obstruction(actor) == block &&
						    Refresh(actor, cell, arrival, now.process, true)) {
							logger::info("portal: resuming blocked companion {:08X} at street exit from {:08X}", actor->GetFormID(), arrival.sourceCell);
							ResumeFollow(actor, cell, player, block);
							continue;
						}
						// Another actor can still be standing underneath the follower.
						// Retry briefly on a settled landing with the same task only.
						if ((player && actor->GetDistance(player) <= 350.f) || ++arrival.attempts < 4) {
							arrival.retry = arrival.seconds + 2.f;
							now.arriving = arrival;
							continue;
						}
						logger::info("portal: left companion {:08X} with native movement at unconfirmed exit from {:08X}", actor->GetFormID(), arrival.sourceCell);
						arrival.blocked = {};
					}
				}
				if (arrival.lostAtExit) continue;
				const auto decision = ArrivalPolicy::Check(arrival.source, now.cache, arrival.seconds,
				    pos.GetDistance(arrival.at), actor->IsPathing() && CanResume(actor, cell));
				if (decision == ArrivalPolicy::Action::Wait || (decision == ArrivalPolicy::Action::Refresh && arrival.seconds < arrival.retry)) {
					now.arriving = arrival;
					continue;
				}
				if (decision != ArrivalPolicy::Action::Refresh) continue;
				if (!Refresh(actor, cell, arrival, now.process)) {
					// A destination can still be streaming. Retry only while this
					// exact failed route survives, never after a successful repair.
					if (++arrival.attempts < 3) {
						arrival.retry = arrival.seconds + 0.5f;
						now.arriving = arrival;
					}
					continue;
				}
				if (auto* mid = actor->GetMiddleHighProcess()) mid->forceNextUpdate = true;
				actor->EvaluatePackage(true, false);
			}
			last.swap(next);
		}
	};
}
