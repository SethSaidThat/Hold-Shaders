#include "Menu.h"
#include "Options.h"
#include "Patches.h"
#include "Planting.h"
#include "ProjectOverrides.h"
#include "Rig.h"
#include "SceneBridge.h"

namespace
{
	void OpenLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			return;
		}
		*path /= std::format("{}.log", Version::PROJECT);

		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log  = std::make_shared<spdlog::logger>("global log", std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);

		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%H:%M:%S] [%^%L%$] %v");

		SKSE::log::info("{} v{}", Version::PROJECT, Version::NAME);
	}

	void OnGameDataReady()
	{
		FoS::scenes::ConnectOStim();
		FoS::menu::Attach();
		FoS::Options::GetSingleton()->Load();
		FoS::ProjectOverrides::GetSingleton()->Rescan();
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			FoS::rig::RestartDriver(player);
		}
	}

	void OnSessionStart()
	{
		FoS::planting::ClearSceneHolds();
		FoS::ProjectOverrides::GetSingleton()->Rescan();
	}

	void RouteMessage(SKSE::MessagingInterface::Message* a_message)
	{
		switch (a_message->type) {
		case SKSE::MessagingInterface::kPostLoad:
			FoS::scenes::ConnectOStim();
			break;

		case SKSE::MessagingInterface::kDataLoaded:
			OnGameDataReady();
			break;

		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			OnSessionStart();
			break;

		default:
			break;
		}
	}
}

extern "C" DLLEXPORT constinit auto SKSEPlugin_Version = []() {
	SKSE::PluginVersionData v;
	v.PluginVersion({ Version::MAJOR, Version::MINOR, Version::PATCH, 0 });
	v.PluginName("FeetOfSkyrim");
	v.AuthorName("TwistedModding");
	v.UsesAddressLibrary();
	v.UsesUpdatedStructs();
	return v;
}();

extern "C" DLLEXPORT bool SKSEAPI SKSEPlugin_Query(const SKSE::QueryInterface* a_skse, SKSE::PluginInfo* a_info)
{
	a_info->infoVersion = SKSE::PluginInfo::kVersion;
	a_info->name        = "FeetOfSkyrim";
	a_info->version     = Version::MAJOR;
	return !a_skse->IsEditor();
}

extern "C" DLLEXPORT bool SKSEAPI SKSEPlugin_Load(const SKSE::LoadInterface* a_skse)
{
	OpenLog();
	SKSE::Init(a_skse, false);

	auto* messaging = SKSE::GetMessagingInterface();
	if (!messaging || !messaging->RegisterListener(RouteMessage)) {
		return false;
	}

	FoS::patches::Apply();

	return true;
}
