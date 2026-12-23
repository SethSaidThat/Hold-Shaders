#pragma once

#include <algorithm>
#include <utility>

namespace Portal::LightScene
{
	// Called with the scene's light queue lock held. The engine can enqueue a
	// second BSLight for the same NiLight when a cell changes scenes.
	template <class Scene>
	void FilterArrivalLights(Scene& a_scene, bool a_roomArrival)
	{
		decltype(a_scene.lightQueueAdd) fresh;
		for (auto& light : a_scene.lightQueueAdd) {
			const auto same = [&](const auto& other) { return other && light && other->light == light->light; };
			if (const auto active = std::ranges::find_if(a_scene.activeLights, same); active != a_scene.activeLights.end()) {
				(*active)->dynamic = light->dynamic;
				// Reparenting the preview breaks geometry pairs. In a room, some
				// geometry belongs to the portal graph, outside the cell's subtree.
				// Preserve the engine's rescan (106335 + 0x10D) once for the
				// original light via its refresh queue, as LightScene::Refresh does.
				if (a_roomArrival && light->light && std::ranges::none_of(a_scene.unk190, same) &&
				    std::ranges::none_of(a_scene.lightQueueRemove, same)) {
					a_scene.unk190.push_back(*active);
				}
			} else if (std::ranges::none_of(a_scene.activeShadowLights, same)) {
				fresh.push_back(light);
			}
		}
		a_scene.lightQueueAdd = std::move(fresh);
	}
}
