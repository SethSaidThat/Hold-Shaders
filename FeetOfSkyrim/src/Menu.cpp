#include "Menu.h"

#include "Diagnostics.h"
#include "Options.h"
#include "Planting.h"
#include "ProjectOverrides.h"

namespace FoS::menu
{
	namespace
	{
		void GeneralTab()
		{
			if (!FUCK::BeginTabItem("$FOS_TabGeneral"_T)) {
				return;
			}
			auto& opts    = Options::GetSingleton()->Get();
			bool  changed = false;

			FUCK::Header("$FOS_SecFootIK"_T);
			const bool wasEnabled = opts.enabled;
			changed |= FUCK::Checkbox("$FOS_Enabled"_T, &opts.enabled, false, false);
			FUCK::SetTooltip("$FOS_EnabledTip"_T);
			if (opts.enabled != wasEnabled) {
				if (opts.enabled) {
					planting::ReseedAll();
				} else {
					planting::ClearAllSeeds();
				}
			}

			const char* solverNames[2] = { "$FOS_SolverCustom"_T, "$FOS_SolverVanilla"_T };
			int         solver = opts.customSolver ? 0 : 1;
			if (FUCK::Combo("$FOS_Solver"_T, &solver, solverNames, 2)) {
				changed = true;
				opts.customSolver = solver == 0;
				if (!opts.customSolver) {
					planting::ReseedAll();
				}
			}
			FUCK::SetTooltip("$FOS_SolverTip"_T);

			FUCK::BeginDisabled(opts.customSolver);
			changed |= FUCK::Checkbox("$FOS_KeepStairs"_T, &opts.forceEnableOnStairs, false, false);
			FUCK::SetTooltip("$FOS_KeepStairsTip"_T);
			changed |= FUCK::Checkbox("$FOS_KeepMoving"_T, &opts.forceEnableWhileMoving, false, false);
			FUCK::SetTooltip("$FOS_KeepMovingTip"_T);
			FUCK::EndDisabled();
			changed |= FUCK::SliderFloat("$FOS_MaxDist"_T, &opts.maxIkDistance, 0.0f, 16384.0f, "%.0f");
			FUCK::SetTooltip("$FOS_MaxDistTip"_T);

			FUCK::Spacing();
			FUCK::Header("$FOS_SecOStim"_T);
			changed |= FUCK::Checkbox("$FOS_OStim"_T, &opts.ostimIntegration, false, false);
			FUCK::SetTooltip("$FOS_OStimTip"_T);

			FUCK::Spacing();
			FUCK::Header("$FOS_SecAutoDisable"_T);
			FUCK::TextWrapped("$FOS_AutoDisableDesc"_T);
			changed |= FUCK::Checkbox("$FOS_Swimming"_T, &opts.suppressWhileSwimming, false, false);
			changed |= FUCK::Checkbox("$FOS_Sitting"_T, &opts.suppressWhileSitting, false, false);
			changed |= FUCK::Checkbox("$FOS_Riding"_T, &opts.suppressWhileMounted, false, false);
			changed |= FUCK::Checkbox("$FOS_Killmoves"_T, &opts.suppressInKillmove, false, false);
			changed |= FUCK::Checkbox("$FOS_Ragdoll"_T, &opts.suppressWhenRagdolled, false, false);

			if (changed) {
				Options::GetSingleton()->Save();
			}
			FUCK::EndTabItem();
		}

		void FeetTab()
		{
			if (!FUCK::BeginTabItem("$FOS_TabFeet"_T)) {
				return;
			}
			auto& opts    = Options::GetSingleton()->Get();
			bool  changed = false;

			FUCK::Header("$FOS_SecCustom"_T);
			FUCK::BeginDisabled(!opts.customSolver);
			changed |= FUCK::SliderFloat("$FOS_SolverLower"_T, &opts.solverLowerMs, 0.0f, 300.0f, "%.0f ms");
			FUCK::SetTooltip("$FOS_SolverLowerTip"_T);
			changed |= FUCK::SliderFloat("$FOS_SolverRaise"_T, &opts.solverRaiseMs, 0.0f, 300.0f, "%.0f ms");
			FUCK::SetTooltip("$FOS_SolverRaiseTip"_T);
			changed |= FUCK::SliderFloat("$FOS_SolverBody"_T, &opts.solverBodyMs, 0.0f, 800.0f, "%.0f ms");
			FUCK::SetTooltip("$FOS_SolverBodyTip"_T);
			changed |= FUCK::SliderFloat("$FOS_SolverSteady"_T, &opts.solverEdgeFrames, 1.0f, 12.0f, "%.0f");
			FUCK::SetTooltip("$FOS_SolverSteadyTip"_T);
			FUCK::EndDisabled();

			FUCK::Spacing();
			FUCK::Header("$FOS_SecWho"_T);
			changed |= FUCK::Checkbox("$FOS_Player"_T, &opts.applyToPlayer, false, false);
			changed |= FUCK::Checkbox("$FOS_Npcs"_T, &opts.applyToNpcs, false, false);

			FUCK::Spacing();
			FUCK::Header("$FOS_SecVanilla"_T);
			FUCK::BeginDisabled(opts.customSolver);
			FUCK::TextWrapped("$FOS_VanillaDesc"_T);
			changed |= FUCK::Checkbox("$FOS_PlantToes"_T, &opts.seedingEnabled, false, false);
			FUCK::SetTooltip("$FOS_PlantToesTip"_T);

			FUCK::BeginDisabled(!opts.seedingEnabled);
			const bool wasDynamic = opts.dynamicSeeding;
			changed |= FUCK::Checkbox("$FOS_MeshToes"_T, &opts.dynamicSeeding, false, false);
			FUCK::SetTooltip("$FOS_MeshToesTip"_T);
			if (opts.dynamicSeeding != wasDynamic) {
				planting::ReseedAll();
			}
			FUCK::BeginDisabled(!opts.dynamicSeeding);
			static float reachApplied = -1.0f;
			bool reachMoving = FUCK::SliderFloat("$FOS_ToeReach"_T, &opts.toeReachScale, 0.5f, 1.2f, "%.2f");
			FUCK::SetTooltip("$FOS_ToeReachTip"_T);
			changed |= reachMoving;
			if (!reachMoving && reachApplied != opts.toeReachScale) {
				if (reachApplied >= 0.0f) {
					planting::ReseedAll();
				}
				reachApplied = opts.toeReachScale;
			}
			FUCK::EndDisabled();
			FUCK::EndDisabled();

			FUCK::Spacing();
			FUCK::Header("$FOS_SecStairs"_T);
			changed |= FUCK::Checkbox("$FOS_Cushion"_T, &opts.edgeCushion, false, false);
			FUCK::SetTooltip("$FOS_CushionTip"_T);
			FUCK::BeginDisabled(!opts.edgeCushion);
			changed |= FUCK::SliderFloat("$FOS_CushionTime"_T, &opts.cushionFrames, 4.0f, 40.0f, "%.0f");
			FUCK::SetTooltip("$FOS_CushionTimeTip"_T);
			FUCK::EndDisabled();

			bool clampChanged = FUCK::Checkbox("$FOS_ClampAnkle"_T, &opts.clampAnkleHeight, false, false);
			FUCK::SetTooltip("$FOS_ClampAnkleTip"_T);
			FUCK::BeginDisabled(!opts.clampAnkleHeight);
			clampChanged |= FUCK::SliderFloat("$FOS_MaxRaise"_T, &opts.maxAnkleRaise, 2.0f, 60.0f, "%.0f");
			clampChanged |= FUCK::SliderFloat("$FOS_MaxLower"_T, &opts.maxAnkleLower, 2.0f, 60.0f, "%.0f");
			FUCK::EndDisabled();
			if (clampChanged) {
				changed = true;
				planting::ReseedAll();
			}

			FUCK::Spacing();
			FUCK::Header("$FOS_SecSlopes"_T);
			changed |= FUCK::Checkbox("$FOS_SlopeGains"_T, &opts.adaptiveGains, false, false);
			FUCK::SetTooltip("$FOS_SlopeGainsTip"_T);
			FUCK::BeginDisabled(!opts.adaptiveGains);
			changed |= FUCK::SliderFloat("$FOS_SlopeAngle"_T, &opts.steepInclineDegrees, 15.0f, 60.0f, "%.0f");
			changed |= FUCK::SliderFloat("$FOS_UphillMult"_T, &opts.steepAscendMult, 0.25f, 3.0f, "%.2f");
			changed |= FUCK::SliderFloat("$FOS_DownhillMult"_T, &opts.steepDescendMult, 0.25f, 3.0f, "%.2f");
			changed |= FUCK::SliderFloat("$FOS_PlantedMult"_T, &opts.steepPlantedMult, 0.25f, 3.0f, "%.2f");
			FUCK::EndDisabled();

			FUCK::EndDisabled();

			FUCK::Spacing();
			FUCK::Header("$FOS_SecExperimental"_T);
			changed |= FUCK::Checkbox("$FOS_CreatureIK"_T, &opts.synthesizeFootIk, false, false);
			FUCK::SetTooltip("$FOS_CreatureIKTip"_T);

			FUCK::Spacing();
			FUCK::Separator();
			FUCK::BeginDisabled(opts.customSolver);
			FUCK::Text("$FOS_ConfigsLoaded"_T, static_cast<int>(ProjectOverrides::GetSingleton()->Size()));
			if (FUCK::Button("$FOS_ReloadConfigs"_T)) {
				ProjectOverrides::GetSingleton()->Rescan();
				planting::ReseedAll();
			}
			FUCK::SameLine();
			if (FUCK::Button("$FOS_Refresh"_T)) {
				planting::ReseedAll();
			}
			FUCK::SetTooltip("$FOS_RefreshTip"_T);
			FUCK::EndDisabled();
			FUCK::SameLine();
			if (FUCK::Button("$FOS_LogFeet"_T)) {
				if (auto* player = RE::PlayerCharacter::GetSingleton()) {
					diag::DumpLegTable(player);
				}
				if (auto* lists = RE::ProcessLists::GetSingleton()) {
					int dumped = 0;
					for (auto& handle : lists->highActorHandles) {
						if (auto actor = handle.get(); actor && dumped < 4) {
							diag::DumpLegTable(actor.get());
							++dumped;
						}
					}
				}
				logger::info("[inspect] --- dump complete ---");
			}
			FUCK::SetTooltip("$FOS_LogFeetTip"_T);

			if (changed) {
				Options::GetSingleton()->Save();
			}
			FUCK::EndTabItem();
		}

		void GainsTab()
		{
			if (!FUCK::BeginTabItem("$FOS_TabGains"_T)) {
				return;
			}
			auto* store   = Options::GetSingleton();
			auto& opts    = store->Get();
			bool  changed = false;

			FUCK::TextWrapped("$FOS_GainsDesc"_T);
			FUCK::Spacing();

			FUCK::BeginDisabled(opts.customSolver);
			changed |= FUCK::Checkbox("$FOS_OverrideGains"_T, &opts.applyGainsToGameSettings, false, false);
			FUCK::SetTooltip("$FOS_OverrideGainsTip"_T);

			FUCK::BeginDisabled(!opts.applyGainsToGameSettings);
			for (int i = 0; i < kGainCount; ++i) {
				changed |= FUCK::DragFloat(kGainTable[i].gameSetting, &opts.gains[i],
					kGainTable[i].dragStep, 0.0f, kGainTable[i].dragMax);
			}
			FUCK::EndDisabled();

			FUCK::Spacing();
			if (FUCK::Button("$FOS_ResetGains"_T)) {
				opts.gains = store->Defaults().gains;
				changed = true;
			}
			FUCK::EndDisabled();

			if (changed) {
				store->Save();
			}
			FUCK::EndTabItem();
		}

		void DebugTab()
		{
			if (!FUCK::BeginTabItem("$FOS_TabDebug"_T)) {
				return;
			}
			auto& opts    = Options::GetSingleton()->Get();
			bool  changed = false;

			changed |= FUCK::Checkbox("$FOS_DebugLog"_T, &opts.debugLogging, false, false);
			FUCK::SetTooltip("$FOS_DebugLogTip"_T);

			FUCK::Spacing();
			FUCK::Separator();
			if (auto* player = RE::PlayerCharacter::GetSingleton()) {
				rig::LegSlot legs[rig::kMaxLegs];
				const int    count = diag::ReadLegs(player, legs);
				if (count > 0) {
					for (int i = 0; i < count; ++i) {
						FUCK::Text("Leg %d (%s): %.2f, %.2f, %.2f",
							i, legs[i].ankleBone, legs[i].toeTarget[0], legs[i].toeTarget[1], legs[i].toeTarget[2]);
					}
				} else {
					FUCK::Text("No foot IK data on the player right now.");
				}
				const auto pos = player->GetPosition();
				FUCK::Text("$FOS_PlayerPos"_T, pos.x, pos.y, pos.z);
			}

			if (changed) {
				Options::GetSingleton()->Save();
			}
			FUCK::EndTabItem();
		}

		class Panel : public FUCK::ITool
		{
		public:
			const char* Name() const override { return "$FOS_ToolName"_T; }
			const char* Group() const override { return nullptr; }

			void Draw() override
			{
				if (FUCK::BeginTabBar("FeetOfSkyrimTabs")) {
					GeneralTab();
					FeetTab();
					GainsTab();
					DebugTab();
					FUCK::EndTabBar();
				}
			}
		};

		Panel g_panel;
	}

	bool Attach()
	{
		if (!FUCK::Connect("FeetOfSkyrim")) {
			logger::info("FUCK not present; no in-game menu. Configure via Data\\SKSE\\Plugins\\FeetOfSkyrim\\FeetOfSkyrim.json.");
			return false;
		}
		FUCK::RegisterTool(&g_panel);
		logger::info("Feet of Skyrim panel registered with FUCK.");
		return true;
	}
}
