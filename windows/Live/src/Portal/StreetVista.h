// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Portal/PortalManager.h"
#include <algorithm>
#include <array>

// StreetLOD streams the blocks in exterior coordinates. In a separate door
// pass the cell scene does not own Skyrim's terrain node. Start the extra
// cull one level below the hidden land root, preserving each level's own
// visibility, bounds and shader state. Never attach it to the indoor world.
namespace Portal::StreetVista
{
	using Terrain = RE::BGSTerrainManager;

	struct View
	{
		// Keep the exact same levels alive through colour and the optional
		// native depth pass. Nothing here survives the call to RenderPortal.
		RE::NiPointer<RE::NiNode> land;
		std::array<RE::NiPointer<RE::NiAVObject>, 16> levels{};
		std::size_t count = 0;

		[[nodiscard]] float FarPlane(float a_streetDepth) const
		{
			return count ? std::max(a_streetDepth, 32.0f * 4096.0f) : a_streetDepth;
		}

		void Cull(const RE::BSCullingProcess::CullingContext& a_pass) const
		{
			if (!count || !a_pass.camera || !a_pass.accumulator || Terrain::GetLODLandRoot().get() != land.get()) {
				return;
			}
			for (std::size_t i = 0; i < count; ++i) {
				const auto& level = levels[i];
				if (level->parent != land.get() || level->GetAppCulled()) {
					continue;
				}
				RE::BSCullingProcess::CullingContext extra;
				extra.accumulator = a_pass.accumulator;
				extra.camera = a_pass.camera;
				extra.cullMode = a_pass.cullMode;
				extra.scene = level;
				RE::BSCullingProcess::Process(extra);
			}
		}
	};

	inline bool Under(const RE::NiAVObject* a_object, const RE::NiAVObject* a_branch)
	{
		for (auto* node = a_object; node; node = node->parent) {
			if (node == a_branch) {
				return true;
			}
		}
		return false;
	}

	[[nodiscard]] inline View Select(RE::TESObjectCELL* a_cell, const RE::ShadowSceneNode* a_scene)
	{
		View view;
		if (!a_cell || !a_scene || Manager::MergeEnabled() || Manager::Merged()) {
			return view;
		}
		const auto door = Manager::ActivePortal();
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* here = player ? player->GetParentCell() : nullptr;
		auto* world = a_cell->GetRuntimeData().worldSpace;
		if (!door || door->cell != a_cell || !here || !here->IsInteriorCell() || !world) {
			return view;
		}

		// City worldspaces can inherit Tamriel's terrain. Reject stale data
		// during a load, a map view or a switch to another world altogether.
		bool ready = false, hidden = false, inScene = false;
		unsigned activeID = 0, ownerID = 0, children = 0, loaded = 0, visible = 0;
		{
			RE::BSSpinLockGuard guard(Terrain::GetCameraTerrainLock());
			const auto* active = Terrain::GetActiveManager();
			auto* land = Terrain::GetLODLandRoot().get();
			const auto* owner = world->GetTerrainManager();
			activeID = active && active->worldSpace ? active->worldSpace->GetFormID() : 0;
			ownerID = owner && owner->worldSpace ? owner->worldSpace->GetFormID() : 0;
			loaded = owner && owner->staticDataLoaded;
			ready = owner && active == owner && loaded && !owner->mapMode;
			if (land) {
				for (const auto& child : land->GetChildren()) {
					if (child) ++children;
					if (child && !child->GetAppCulled()) ++visible;
				}
			}
			hidden = land && land->GetAppCulled();
			inScene = Under(land, a_scene);
			if (ready && land && !inScene && !Under(a_scene, land) && land != Terrain::GetLODRoot().get()) {
				// Limit this pass to the native landscape. In particular, never
				// pull instanced trees into a second shadow or colour batch.
				auto* trees = Terrain::GetTreeNode().get();
				auto* objects = Terrain::GetLODObjectRoot().get();
				auto* water = Terrain::GetWaterNode().get();
				view.land.reset(land);
				for (const auto& level : land->GetChildren()) {
					if (!level || level->parent != land || level->GetAppCulled() ||
					    Under(trees, level.get()) || Under(objects, level.get()) || Under(water, level.get())) {
						continue;
					}
					if (view.count == view.levels.size()) {
						// A nonstandard scene graph should retain the regular view.
						view.count = 0;
						break;
					}
					// The engine creates the containers before it streams the first mesh.
					auto* node = level->AsNode();
					if (!node || std::any_of(node->GetChildren().begin(), node->GetChildren().end(),
					        [](const auto& child) { return child && !child->GetAppCulled(); }))
						view.levels[view.count++] = level;
				}
			}
		}
		// Log initial loading and the first usable frame without walking
		// the terrain mesh or writing a line on every rendered frame.
		static thread_local std::uint32_t previousDoor = 0, reports = 0;
		static thread_local bool hadLand = false;
		static thread_local unsigned lastVisible = ~0u;
		if (reports < 16 && (previousDoor != door->sourceDoor || lastVisible != visible || hadLand != (view.count != 0))) {
			lastVisible = visible;
			previousDoor = door->sourceDoor;
			hadLand = view.count != 0;
			++reports;
			logger::info("portal: terrain {:08X} -> {:08X} world={:08X} ready={} hidden={} inScene={} levels={} active={:08X} owner={:08X} loaded={} children={} visible={}",
				door->sourceDoor, door->linkedDoor, world->GetFormID(), ready, hidden, inScene, view.count, activeID, ownerID, loaded, children, visible);
		}
		return view;
	}
}
