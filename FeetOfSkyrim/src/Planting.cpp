#include "Planting.h"

#include "MeshToe.h"
#include "Options.h"
#include "ProjectOverrides.h"
#include "Rig.h"
#include "Synthesis.h"
#include "Util.h"
#include "Vec.h"

#include <chrono>
#include <format>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace FoS::planting
{
	namespace
	{
		std::unordered_set<RE::FormID> g_holds;
		std::mutex                     g_holdLock;

		std::unordered_map<std::uint64_t, std::chrono::steady_clock::time_point> g_seedRetry;
		std::mutex                                                               g_seedLock;

		void ClearSeeds(RE::Actor* a_actor)
		{
			if (!a_actor) {
				return;
			}
			auto graph = rig::ActiveGraph(a_actor);
			if (!graph) {
				return;
			}
			const rig::RigView view = rig::GetView(graph.get());
			if (!view.driverInfo) {
				return;
			}
			rig::ClearToeTargets(view.driverInfo);
			rig::RestartDriver(a_actor);
		}

		template <class Fn>
		void ForEachLoadedActor(Fn&& a_fn)
		{
			if (auto* player = RE::PlayerCharacter::GetSingleton()) {
				a_fn(player);
			}
			if (auto* lists = RE::ProcessLists::GetSingleton()) {
				for (auto& handle : lists->highActorHandles) {
					if (auto actor = handle.get()) {
						a_fn(actor.get());
					}
				}
			}
		}

		bool WriteToe(std::uint64_t a_driverInfo, int a_leg, const RE::NiPoint3& a_toe,
			const std::string& a_source, const std::string& a_project, const char* a_bone)
		{
			const int rc = rig::SeedToeTarget(a_driverInfo, a_leg, a_toe);
			if (rc == 1) {
				logger::info("[seed] project '{}' leg {}: {} toe ({:.3f}, {:.3f}, {:.3f}), ankle '{}'",
					a_project, a_leg, a_source, a_toe.x, a_toe.y, a_toe.z, a_bone);
			} else if (rc == -2) {
				logger::info("[seed] leg[{}]: fault writing toe target (project={})", a_leg, a_project);
			}
			return rc != 0;
		}
	}

	bool ShouldSuppress(RE::Actor* a_actor, const OptionSet& a_opts)
	{
		if (a_opts.suppressInKillmove && a_actor->IsInKillMove()) {
			return true;
		}
		if (auto* state = a_actor->AsActorState()) {
			if (a_opts.suppressWhileSwimming && state->IsSwimming()) {
				return true;
			}
			if (a_opts.suppressWhileSitting && state->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) {
				return true;
			}
			if (a_opts.suppressWhenRagdolled && state->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) {
				return true;
			}
		}
		if (a_opts.suppressWhileMounted && a_actor->IsOnMount()) {
			return true;
		}
		return false;
	}

	bool WithinIkRange(RE::Actor* a_actor, float a_limit)
	{
		if (a_limit <= 0.0f) {
			return true;
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || a_actor == player) {
			return true;
		}
		return vec::LengthSq(a_actor->GetPosition() - player->GetPosition()) <= a_limit * a_limit;
	}

	void SeedActor(RE::Actor* a_actor)
	{
		const auto& opts = Options::GetSingleton()->Get();
		if (!a_actor || !opts.enabled || !opts.seedingEnabled) {
			return;
		}
		const bool isPlayer = a_actor == RE::PlayerCharacter::GetSingleton();
		if ((isPlayer && !opts.applyToPlayer) || (!isPlayer && !opts.applyToNpcs)) {
			return;
		}
		const bool debug = opts.debugLogging;

		auto* base = a_actor->GetActorBase();
		if (!base || !base->race) {
			return;
		}
		if (!rig::RaceAllowsFootIk(base->race)) {
			return;
		}
		auto* root = a_actor->Get3D();
		if (!root || !a_actor->GetCharController()) {
			return;
		}
		auto* cell = a_actor->GetParentCell();
		if (!cell || !cell->GetbhkWorld()) {
			return;
		}

		auto graph = rig::ActiveGraph(a_actor);
		if (!graph) {
			return;
		}
		const std::string project = rig::ProjectName(graph.get());

		const rig::RigView view = rig::GetView(graph.get());
		if (view.access == rig::Access::kNoDriverInfo && opts.synthesizeFootIk) {
			synth::BuildDriverInfo(a_actor);
			return;
		}
		if (view.access != rig::Access::kOk) {
			if (debug) {
				logger::info("[seed] {}: rig not readable (state {}, project={})",
					util::ActorLabel(a_actor), static_cast<int>(view.access), project);
			}
			return;
		}
		rig::CaptureDonor(view.driverInfo);

		const auto* tuning = ProjectOverrides::GetSingleton()->Lookup(project);
		const bool  offsetsUsable = tuning && !tuning->toeOffsets.empty() &&
		                           static_cast<int>(tuning->toeOffsets.size()) == view.legCount;
		if (tuning && !offsetsUsable && debug) {
			logger::info("[seed] {}: override lists {} leg(s) but the driver has {} (project={}); offsets ignored",
				util::ActorLabel(a_actor), tuning->toeOffsets.size(), view.legCount, project);
		}
		if (!offsetsUsable && !opts.dynamicSeeding) {
			return;
		}

		for (int i = 0; i < view.legCount; ++i) {
			if (opts.clampAnkleHeight) {
				rig::ClampAnkleHeights(view.driverInfo, i, opts.maxAnkleRaise, opts.maxAnkleLower);
			}
			const auto& slot = view.legs[i];
			const RE::NiPoint3 current{ slot.toeTarget[0], slot.toeTarget[1], slot.toeTarget[2] };
			if (vec::LengthSq(current) > 1.0f) {
				continue;
			}
			if (!slot.ankleBone[0]) {
				if (debug) {
					logger::info("[seed] leg[{}]: ankle bone name empty (project={})", i, project);
				}
				continue;
			}
			auto* ankle = root->GetObjectByName(RE::BSFixedString(slot.ankleBone));
			if (!ankle) {
				if (debug) {
					logger::info("[seed] leg[{}]: bone '{}' not in the loaded 3D (project={})", i, slot.ankleBone, project);
				}
				continue;
			}

			if (opts.dynamicSeeding) {
				const float  reach = (tuning && tuning->toeReach >= 0.0f) ? tuning->toeReach : opts.toeReachScale;
				RE::NiPoint3 toe;
				if (mesh::FindToePoint(root, ankle, toe) &&
					(toe = toe * reach, vec::LengthSq(toe) >= 1.0f)) {
					if (WriteToe(view.driverInfo, i, toe, "mesh", project, slot.ankleBone)) {
						continue;
					}
				} else if (debug) {
					logger::info("[seed] leg[{}]: mesh scan found nothing under the ankle (project={}, ankle='{}')",
						i, project, slot.ankleBone);
				}
			}

			if (!offsetsUsable) {
				continue;
			}
			const RE::NiPoint3& offset = tuning->toeOffsets[static_cast<std::size_t>(i)];
			if (vec::LengthSq(offset) < 1.0f) {
				continue;
			}
			const RE::NiPoint3 modelSpace = vec::Rotate(root->world.rotate, offset);
			const RE::NiPoint3 ankleSpace = vec::Unrotate(ankle->world.rotate, modelSpace);

			WriteToe(view.driverInfo, i, ankleSpace,
				std::format("override ({}, {}, {})", offset.x, offset.y, offset.z), project, slot.ankleBone);
		}
	}

	void DriverTick(RE::Actor* a_actor, void* a_driver, bool a_wake)
	{
		const auto driver = reinterpret_cast<std::uint64_t>(a_driver);
		if (a_wake && rig::DriverSuspended(driver)) {
			rig::SuspendDriver(a_actor, false);
		}
		if (!Options::GetSingleton()->Get().seedingEnabled) {
			return;
		}
		const auto now = std::chrono::steady_clock::now();
		{
			std::scoped_lock lock(g_seedLock);
			const auto it = g_seedRetry.find(driver);
			if (it != g_seedRetry.end() && now < it->second) {
				return;
			}
			if (g_seedRetry.size() > 256) {
				std::erase_if(g_seedRetry, [&](const auto& kv) { return kv.second < now; });
			}
			g_seedRetry[driver] = now + std::chrono::seconds(1);
		}
		SeedActor(a_actor);
	}

	void SetSceneHold(RE::Actor* a_actor, bool a_hold)
	{
		if (!a_actor) {
			return;
		}
		std::scoped_lock lock(g_holdLock);
		if (a_hold) {
			g_holds.insert(a_actor->GetFormID());
		} else {
			g_holds.erase(a_actor->GetFormID());
		}
	}

	bool IsHeld(RE::Actor* a_actor)
	{
		std::scoped_lock lock(g_holdLock);
		return g_holds.contains(a_actor->GetFormID());
	}

	void ClearSceneHolds()
	{
		std::scoped_lock lock(g_holdLock);
		g_holds.clear();
	}

	void HoldDriver(RE::Actor* a_actor, bool a_hold)
	{
		if (!Options::GetSingleton()->Get().enabled) {
			return;
		}
		rig::SuspendDriver(a_actor, a_hold);
	}

	void ReseedActor(RE::Actor* a_actor)
	{
		if (!a_actor || !Options::GetSingleton()->Get().enabled) {
			return;
		}
		ClearSeeds(a_actor);
		SeedActor(a_actor);
		rig::RestartDriver(a_actor);
	}

	void ReseedAll()
	{
		if (!Options::GetSingleton()->Get().enabled) {
			return;
		}
		logger::info("[seed] reseeding every loaded actor...");
		ForEachLoadedActor([](RE::Actor* a_actor) { ReseedActor(a_actor); });
	}

	void ClearAllSeeds()
	{
		logger::info("[seed] erasing all toe targets on loaded actors (vanilla ankle-only planting).");
		ForEachLoadedActor([](RE::Actor* a_actor) { ClearSeeds(a_actor); });
	}
}
