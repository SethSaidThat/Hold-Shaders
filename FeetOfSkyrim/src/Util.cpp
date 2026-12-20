#include "Util.h"

#include <fstream>

#include <nlohmann/json.hpp>

namespace FoS::util
{
	std::string ToLower(std::string a_text)
	{
		for (auto& ch : a_text) {
			ch = static_cast<char>(::tolower(static_cast<unsigned char>(ch)));
		}
		return a_text;
	}

	const char* ActorLabel(RE::Actor* a_actor)
	{
		return a_actor == RE::PlayerCharacter::GetSingleton() ? "Player" : a_actor->GetName();
	}

	nlohmann::json ReadJsonFile(const std::filesystem::path& a_path)
	{
		std::ifstream stream(a_path);
		if (!stream) {
			return nlohmann::json(nlohmann::json::value_t::discarded);
		}
		return nlohmann::json::parse(stream, nullptr, false, true);
	}
}
