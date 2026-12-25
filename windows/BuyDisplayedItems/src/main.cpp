#include "Hooks.h"
#include "Manager.h"
#include "NPCRegistry.h"
#include "Settings.h"
#include "Strings.h"
#include "UI.h"

void MessageHandler(SKSE::MessagingInterface::Message* a_message)
{
	switch (a_message->type) {
	case SKSE::MessagingInterface::kPostLoad:
		Settings::GetSingleton().Load();
		Strings::Load();
		Hooks::Install();
		break;
	case SKSE::MessagingInterface::kDataLoaded:
		Manager::Register();
		Manager::GetSingleton()->BuildShopFactionCache();
		Manager::GetSingleton()->BuildBuyPriceCache();
		NPCRegistry::GetSingleton().BuildCache();
		UI::Register();
		break;
	default:
		break;
	}
}

void InitializeLog()
{
	auto path = logger::log_directory();
	if (!path) {
		stl::report_and_fail("Failed to find standard logging directory"sv);
	}

	*path /= std::format("{}.log", Version::PROJECT);
	auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
	auto log  = std::make_shared<spdlog::logger>("global log"s, std::move(sink));

	log->set_level(spdlog::level::debug);
	log->flush_on(spdlog::level::debug);

	spdlog::set_default_logger(std::move(log));
	spdlog::set_pattern("[%l] %v"s);

	logger::info("{} v{}", Version::PROJECT, Version::NAME);
	logger::info("Modhold Core build 3.2.1: books are read where they lie; hold the key to buy one");
}

// What SKSE reads before it loads the DLL. The author's own build tool writes this by itself (the same name and flags as
// in the released 3.2 DLL); a CMake build has to say it.
SKSEPluginInfo(
	.Version = REL::Version{ 3, 2, 1, 0 },
	.Name = "zBuyDisplayedItems",
	.Author = "Buy Displayed Items NG 3.2; Modhold Core build",
	.StructCompatibility = SKSE::StructCompatibility::Independent,
	.RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary)

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	InitializeLog();

	logger::info("Game version : {}", a_skse->RuntimeVersion().string());

	SKSE::Init(a_skse, { .trampoline = true, .trampolineSize = 1 << 10 });

	const auto messaging = SKSE::GetMessagingInterface();
	messaging->RegisterListener(MessageHandler);

	return true;
}
