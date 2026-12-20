#include "ProjectOverrides.h"

#include "Options.h"
#include "Util.h"

#include <filesystem>
#include <format>

#include <nlohmann/json.hpp>

namespace FoS
{
	namespace
	{
		bool ParseToeOffsets(const nlohmann::json& a_json, const std::string& a_file, std::vector<RE::NiPoint3>& a_out)
		{
			const auto it = a_json.find("legs");
			if (it == a_json.end()) {
				return true;
			}
			if (!it->is_array()) {
				logger::warn("Override {}: \"legs\" must be an array of [x, y, z] entries; key ignored.", a_file);
				return true;
			}
			for (const auto& leg : *it) {
				if (!leg.is_array() || leg.size() != 3 ||
					!leg[0].is_number() || !leg[1].is_number() || !leg[2].is_number()) {
					logger::warn("Override {}: leg {} is not an [x, y, z] number triple; file skipped.", a_file, a_out.size());
					return false;
				}
				a_out.emplace_back(leg[0].get<float>(), leg[1].get<float>(), leg[2].get<float>());
			}
			return true;
		}

		std::vector<std::string> ParseProjectNames(const nlohmann::json& a_json)
		{
			std::vector<std::string> names;
			const auto it = a_json.find("project");
			if (it == a_json.end()) {
				return names;
			}
			if (it->is_string()) {
				names.push_back(it->get<std::string>());
			} else if (it->is_array()) {
				for (const auto& name : *it) {
					if (name.is_string()) {
						names.push_back(name.get<std::string>());
					}
				}
			}
			return names;
		}
	}

	void ProjectOverrides::Rescan()
	{
		_byProject.clear();

		std::error_code ec;
		if (!std::filesystem::exists(kOverrideDir, ec)) {
			logger::info("Override directory {} not found; no per-project tuning loaded.", kOverrideDir);
			return;
		}

		const bool debug = Options::GetSingleton()->Get().debugLogging;

		for (const auto& entry : std::filesystem::directory_iterator(kOverrideDir, ec)) {
			if (ec || !entry.is_regular_file()) {
				continue;
			}
			const auto& path = entry.path();
			const auto  file = path.string();
			if (_stricmp(path.extension().string().c_str(), ".json") != 0) {
				continue;
			}

			const auto json = util::ReadJsonFile(path);
			if (json.is_discarded() || !json.is_object()) {
				logger::warn("Couldn't read override {} (missing or invalid JSON); skipped.", file);
				continue;
			}

			const auto names = ParseProjectNames(json);
			if (names.empty()) {
				logger::warn("Override {}: missing \"project\" (string or array of behavior project names); skipped.", file);
				continue;
			}

			ProjectTuning tuning;
			if (const auto it = json.find("toeReachScale"); it != json.end() && it->is_number()) {
				tuning.toeReach = it->get<float>();
			}
			if (!ParseToeOffsets(json, file, tuning.toeOffsets)) {
				continue;
			}

			for (const auto& name : names) {
				ProjectTuning copy = tuning;
				if (debug) {
					logger::info("  project '{}' -> {} toe offset(s), toeReach={}",
						name, copy.toeOffsets.size(),
						copy.toeReach < 0.0f ? std::string{ "<global>" } : std::format("{:.2f}", copy.toeReach));
				}
				_byProject[util::ToLower(name)] = std::move(copy);
			}
			logger::info("[overrides] took in {}", file);
		}

		logger::info("Loaded {} per-project override(s).", _byProject.size());
	}

	const ProjectTuning* ProjectOverrides::Lookup(std::string_view a_project) const
	{
		const auto it = _byProject.find(util::ToLower(std::string(a_project)));
		return it != _byProject.end() ? &it->second : nullptr;
	}
}
