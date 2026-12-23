#pragma once

#include <unordered_map>

namespace Portal::CameraLimit
{
	// Hair and equipment can be replaced between camera updates. Hold each
	// shape until its hide is paired with exactly one restore, even if it
	// leaves the player's scene graph before the camera backs away.
	template <class Handle>
	class CameraShapes
	{
		using Shape = typename Handle::element_type;
		struct Entry
		{
			Handle keep;
			bool seen = true;
		};
		std::unordered_map<Shape*, Entry> owned;

	public:
		void Visit(Shape* shape, void (*hide)(Shape*))
		{
			if (auto found = owned.find(shape); found != owned.end()) {
				found->second.seen = true;
				// A face update can clear the bit on the existing mesh.
				// Its original Pristine record still belongs to us.
				if (!shape->GetAppCulled()) shape->SetAppCulled(true);
			} else if (!shape->GetAppCulled()) {
				owned.emplace(shape, Entry{ Handle(shape) });
				hide(shape);
			}
		}

		void Finish(void (*show)(Shape*))
		{
			for (auto it = owned.begin(); it != owned.end();) {
				if (it->second.seen) {
					it->second.seen = false;
					++it;
				} else {
					show(it->first);
					it = owned.erase(it);
				}
			}
		}

		void Clear(void (*show)(Shape*))
		{
			for (const auto& pair : owned) show(pair.first);
			owned.clear();
		}
	};
}
