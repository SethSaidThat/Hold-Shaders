#include "Options.h"

#include "Util.h"

#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

namespace FoS
{
	namespace
	{
		constexpr auto kStorePath = "Data\\SKSE\\Plugins\\FeetOfSkyrim\\FeetOfSkyrim.json";

		struct BoolSetting
		{
			const char* section;
			const char* key;
			bool OptionSet::* field;
		};

		struct FloatSetting
		{
			const char* section;
			const char* key;
			float OptionSet::* field;
		};

		constexpr BoolSetting kBoolSettings[] = {
			{ "general", "enabled", &OptionSet::enabled },
			{ "general", "customSolver", &OptionSet::customSolver },
			{ "general", "forceEnableOnStairs", &OptionSet::forceEnableOnStairs },
			{ "general", "forceEnableWhileMoving", &OptionSet::forceEnableWhileMoving },
			{ "general", "ostimIntegration", &OptionSet::ostimIntegration },
			{ "general", "debugLogging", &OptionSet::debugLogging },
			{ "seeding", "extraRaycasts", &OptionSet::seedingEnabled },
			{ "seeding", "dynamicSeeding", &OptionSet::dynamicSeeding },
			{ "seeding", "applyToPlayer", &OptionSet::applyToPlayer },
			{ "seeding", "applyToNPCs", &OptionSet::applyToNpcs },
			{ "suppress", "whileSwimming", &OptionSet::suppressWhileSwimming },
			{ "suppress", "whileSitting", &OptionSet::suppressWhileSitting },
			{ "suppress", "whileMounted", &OptionSet::suppressWhileMounted },
			{ "suppress", "inKillmove", &OptionSet::suppressInKillmove },
			{ "suppress", "whenRagdolled", &OptionSet::suppressWhenRagdolled },
			{ "adaptiveGains", "enabled", &OptionSet::adaptiveGains },
			{ "stairJitter", "edgeCushion", &OptionSet::edgeCushion },
			{ "stairJitter", "clampAnkleHeight", &OptionSet::clampAnkleHeight },
			{ "experimental", "synthesizeFootIk", &OptionSet::synthesizeFootIk },
			{ "gains", "applyToGameSettings", &OptionSet::applyGainsToGameSettings },
		};

		constexpr FloatSetting kFloatSettings[] = {
			{ "general", "maxIkDistance", &OptionSet::maxIkDistance },
			{ "seeding", "toeReachScale", &OptionSet::toeReachScale },
			{ "adaptiveGains", "steepInclineDegrees", &OptionSet::steepInclineDegrees },
			{ "adaptiveGains", "ascendMult", &OptionSet::steepAscendMult },
			{ "adaptiveGains", "descendMult", &OptionSet::steepDescendMult },
			{ "adaptiveGains", "plantedMult", &OptionSet::steepPlantedMult },
			{ "stairJitter", "cushionFrames", &OptionSet::cushionFrames },
			{ "stairJitter", "edgeThreshold", &OptionSet::edgeThreshold },
			{ "stairJitter", "maxAnkleRaise", &OptionSet::maxAnkleRaise },
			{ "stairJitter", "maxAnkleLower", &OptionSet::maxAnkleLower },
			{ "solver", "footLowerMs", &OptionSet::solverLowerMs },
			{ "solver", "footRaiseMs", &OptionSet::solverRaiseMs },
			{ "solver", "bodySettleMs", &OptionSet::solverBodyMs },
			{ "solver", "edgeHoldFrames", &OptionSet::solverEdgeFrames },
			{ "solver", "stepNoise", &OptionSet::solverStepNoise },
		};

		template <class T>
		T Get(const nlohmann::json& a_root, const char* a_section, const char* a_key, T a_fallback)
		{
			const auto section = a_root.find(a_section);
			if (section == a_root.end() || !section->is_object()) {
				return a_fallback;
			}
			const auto key = section->find(a_key);
			if (key == section->end()) {
				return a_fallback;
			}
			try {
				return key->get<T>();
			} catch (...) {
				return a_fallback;
			}
		}

		nlohmann::json ToJson(const OptionSet& a_options)
		{
			nlohmann::json j;
			for (const auto& setting : kBoolSettings) {
				j[setting.section][setting.key] = a_options.*(setting.field);
			}
			for (const auto& setting : kFloatSettings) {
				j[setting.section][setting.key] = a_options.*(setting.field);
			}
			for (int i = 0; i < kGainCount; ++i) {
				j["gains"][kGainTable[i].jsonKey] = a_options.gains[i];
			}
			return j;
		}

		void FromJson(const nlohmann::json& a_json, OptionSet& a_options, const OptionSet& a_defaults)
		{
			for (const auto& setting : kBoolSettings) {
				a_options.*(setting.field) = Get(a_json, setting.section, setting.key, a_defaults.*(setting.field));
			}
			for (const auto& setting : kFloatSettings) {
				a_options.*(setting.field) = Get(a_json, setting.section, setting.key, a_defaults.*(setting.field));
			}
			for (int i = 0; i < kGainCount; ++i) {
				a_options.gains[i] = Get(a_json, "gains", kGainTable[i].jsonKey, a_defaults.gains[i]);
			}
		}

		bool WriteStore(const nlohmann::json& a_json)
		{
			std::error_code ec;
			std::filesystem::create_directories(std::filesystem::path(kStorePath).parent_path(), ec);
			std::ofstream stream(kStorePath, std::ios::trunc);
			if (!stream) {
				return false;
			}
			stream << a_json.dump(2) << '\n';
			return static_cast<bool>(stream);
		}
	}

	void Options::Load()
	{
		std::error_code ec;
		if (std::filesystem::exists(kStorePath, ec)) {
			const auto json = util::ReadJsonFile(kStorePath);
			if (json.is_discarded() || !json.is_object()) {
				logger::warn("{} is not valid JSON; running on defaults.", kStorePath);
				_current = _defaults;
			} else {
				FromJson(json, _current, _defaults);
			}
		} else {
			_current = _defaults;
			WriteStore(ToJson(_current));
			logger::info("Wrote default options to {}", kStorePath);
		}

		if (_current.applyGainsToGameSettings) {
			ApplyGainsToGameSettings();
		}
		logger::info("Options loaded (enabled={}, dynamicSeeding={}, ostim={}).",
			_current.enabled, _current.dynamicSeeding, _current.ostimIntegration);
	}

	void Options::Save()
	{
		if (!WriteStore(ToJson(_current))) {
			logger::warn("Couldn't write options to {}", kStorePath);
		}
		if (_current.applyGainsToGameSettings) {
			ApplyGainsToGameSettings();
		}
	}

	void Options::ApplyGainsToGameSettings() const
	{
		auto* collection = RE::GameSettingCollection::GetSingleton();
		if (!collection) {
			return;
		}
		for (int i = 0; i < kGainCount; ++i) {
			if (auto* setting = collection->GetSetting(kGainTable[i].gameSetting)) {
				setting->data.f = _current.gains[i];
			}
		}
	}
}
