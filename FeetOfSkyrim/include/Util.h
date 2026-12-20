#pragma once

#include <filesystem>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace FoS::util
{
	[[nodiscard]] std::string ToLower(std::string a_text);
	[[nodiscard]] const char* ActorLabel(RE::Actor* a_actor);
	[[nodiscard]] nlohmann::json ReadJsonFile(const std::filesystem::path& a_path);
}
