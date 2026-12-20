#pragma once

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace FoS
{
	struct ProjectTuning
	{
		float                     toeReach = -1.0f;
		std::vector<RE::NiPoint3> toeOffsets;
	};

	class ProjectOverrides : public REX::Singleton<ProjectOverrides>
	{
	public:
		void Rescan();

		[[nodiscard]] const ProjectTuning* Lookup(std::string_view a_project) const;
		[[nodiscard]] std::size_t          Size() const { return _byProject.size(); }

	private:
		static constexpr auto kOverrideDir = "Data\\SKSE\\Plugins\\FeetOfSkyrim\\Projects";

		std::unordered_map<std::string, ProjectTuning> _byProject;
	};
}
