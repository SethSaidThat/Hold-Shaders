#include "Portal/PortalRender.h"
#include "FrameHooks.h"
#include "Portal/PortalManager.h"
#include "Portal/RemoteCell.h"
#include "Portal/StreetReload.h"
#include "Render/Backend.h"
#include "Probe.h"
#include "Paths.h"

#include <atomic>

// Match the executable before CommonLib opens the user's address database.
// SKSE's GOG build tag is not part of the on-disk file version.
namespace {
constexpr REL::Version supportedAE[]{
    {1,6,318,0}, {1,6,323,0}, {1,6,342,0}, {1,6,353,0},
    {1,6,629,0}, {1,6,640,0}, {1,6,659,1}, {1,6,1130,0},
    {1,6,1170,0}, {1,6,1179,1}, {1,7,99,0}, {1,7,104,0}
};
bool Accept(const SKSE::QueryInterface* api)
{
    if (!api || api->IsEditor()) return false;
    const auto ver=api->RuntimeVersion();
    return ver == REL::Version{1,5,97,0} || std::ranges::find(supportedAE,ver)!=std::end(supportedAE);
}
template<std::size_t... I>
constexpr auto Releases(std::index_sequence<I...>) {
    return SKSE::PluginDeclaration::RuntimeCompatibility(supportedAE[I]...);
}
}
SKSE_EXPORT constinit SKSE::PluginDeclaration SKSEPlugin_Version({
    .Version = REL::Version{ PLUGIN_VERSION_MAJOR, PLUGIN_VERSION_MINOR, PLUGIN_VERSION_PATCH, 0 },
    .Name = PLUGIN_NAME,
    .Author = "Ckw25 (Windows NG); Hold Shaders build by SethSaidThat (Modhold)",
    .StructCompatibility = SKSE::StructCompatibility::Independent,
    .RuntimeCompatibility = Releases(std::make_index_sequence<std::size(supportedAE)>{})});

SKSE_PLUGIN_QUERY(const SKSE::QueryInterface* api, SKSE::PluginInfo* info)
{
    if (!info) return false;
    info->infoVersion=SKSE::PluginInfo::kVersion;
    info->name=SKSEPlugin_Version.GetName().data();
    info->version=SKSEPlugin_Version.GetVersion().pack();
    return Accept(api);
}

namespace
{
	void LogSaveState(const char* phase)
	{
		const auto* player = RE::PlayerCharacter::GetSingleton();
		const auto* cell = player ? player->GetParentCell() : nullptr;
		logger::info("save: {} cell={:08X}", phase, cell ? cell->GetFormID() : 0);
	}

	// SKSE sends DataLoaded after all plugins have registered, but it calls the
	// listeners in the order they registered, which is the DLL load order: HoldWindows
	// (H) before SeamlessSkyrim (S) (Seth's skse64.log, 23 Dec: handles 92 and 168;
	// skse64 PluginManager::Dispatch_Message walks the list front to back). So at our
	// kDataLoaded Open World has not yet installed its render hooks (its own kDataLoaded,
	// Portal::Manager::Install). Only one renderer may own cell streaming and Havok.
	//
	// Hold Windows 1.1.2-hold.3 (cards F2631/F2632): with Open World 0.15.0 the windows join
	// it at once if its hooks are already in, else at the first kPreLoadGame, kNewGame or
	// kPostLoadGame (SKSE sends them from the save manager's LoadGame and the new-game quest
	// start, long after every kDataLoaded and before a game world is drawn), or, for a game
	// started without either (coc from the main menu), the first time the Loading Menu closes
	// with Open World's hooks in. 1.1.2-hold.2 gave up at kDataLoaded ("did not install the
	// expected render hooks first"). No timer and no frame polling: only these events.
	enum class ViewMode { Starting, Independent, WaitingForOpenWorld, Shared, Disabled };
	std::atomic<ViewMode> mode{ ViewMode::Starting };
	std::atomic_bool      shareStarted{ false };  // once: InstallShared runs at most one time, whichever path comes first
	std::atomic_bool      menuTaskQueued{ false };

	// a_fromMenu: the Loading Menu path. It can close while kDataLoaded is still running on the
	// loader thread (Open World's hooks not in yet); then it keeps waiting instead of giving up.
	void ShareWithOpenWorld(bool a_fromMenu)
	{
		if (mode.load() != ViewMode::WaitingForOpenWorld) return;
		if (a_fromMenu && !Portal::Render::OpenWorldHooksIn()) return;
		if (shareStarted.exchange(true)) return;
		if (Portal::Render::InstallShared()) {
			mode = ViewMode::Shared;
			logger::info("Windows NG: sharing live scenes with Open World{}", a_fromMenu ? " (after the first loading screen)" : "");
		} else {
			mode = ViewMode::Disabled;
		}
	}

	// The Loading Menu event can come on the loading thread while it holds the menu event lock
	// (see Portal/Travel.cpp LoadingScreenSink), so the sink only queues one task: SKSE runs it
	// before the frame goes on (one task per close at most, never queued again by itself).
	struct LoadingMenuCloseSink : RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (a_event && !a_event->opening && a_event->menuName == RE::LoadingMenu::MENU_NAME &&
			    mode.load() == ViewMode::WaitingForOpenWorld && !shareStarted.load() && !menuTaskQueued.exchange(true)) {
				SKSE::GetTaskInterface()->AddTask([] {
					ShareWithOpenWorld(true);
					menuTaskQueued = false;
				});
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};
	LoadingMenuCloseSink loadingMenuClose;

	void OnSKSEMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg) return;
		using Message = SKSE::MessagingInterface;
		if (a_msg->type == Message::kDataLoaded) {
			if (mode != ViewMode::Starting) return;
			// Hold Shaders change: Windows NG's own DLL installed beside this one would hook the same
			// game code twice. It is the player's own pick, so this one steps aside, before any hook.
			if (::GetModuleHandleW(L"WindowsNG.dll")) {
				mode = ViewMode::Disabled;
				logger::warn("Hold Windows: WindowsNG.dll is installed too; Hold Windows stays off and Windows NG draws the windows");
				return;
			}
			if (::GetModuleHandleW(L"SeamlessSkyrim.dll")) {
				mode = ViewMode::Disabled;
				const auto* plugin = SKSE::GetPluginInfo("SeamlessSkyrim");
				if (!plugin || plugin->version != REL::Version{0,15,0,0}.pack()) {
					logger::warn("Hold Windows: Open World's SeamlessSkyrim.dll is version {}, not 0.15.0; windows stay off with it (update Open World to 0.15.0)",
						plugin ? REL::Version::unpack(plugin->version).string(".") : std::string("unknown"));
				} else if (Portal::Render::OpenWorldHooksIn()) {
					mode = ViewMode::WaitingForOpenWorld;
					ShareWithOpenWorld(false);
				} else {
					mode = ViewMode::WaitingForOpenWorld;
					if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&loadingMenuClose);
					logger::info("Hold Windows: Open World puts its render hooks in after this point; the windows join it when a game is loaded or started");
				}
				return;
			}
			mode = ViewMode::Independent;
		}
		if (mode == ViewMode::WaitingForOpenWorld &&
		    (a_msg->type == Message::kPreLoadGame || a_msg->type == Message::kNewGame || a_msg->type == Message::kPostLoadGame)) {
			ShareWithOpenWorld(false);
		}
		if (mode != ViewMode::Independent) {
			if (mode == ViewMode::Shared) {
				if (a_msg->type == Message::kPreLoadGame || a_msg->type == Message::kNewGame) {
					FrameHooks::loadingSave = a_msg->type == Message::kPreLoadGame;
					Portal::Render::ForgetExteriorWeather();
				} else if (a_msg->type == Message::kPostLoadGame) {
					FrameHooks::loadingSave = false;
				}
			}
			return;
		}
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			// Event sources, the data handler and the renderer's swap chain all exist by now.
			Portal::Manager::Install();
			FrameHooks::Install();
			break;
		// A load replaces the world the portal refers to; the manager attaches again afterwards.
		case SKSE::MessagingInterface::kPreLoadGame:
			FrameHooks::loadingSave = true;
			LogSaveState("pre-load");
			Portal::Manager::LetGoOfWorld("loading a save");
			// The incoming save can reuse a detached actor after its old portal
			// graph is gone. Clear these cells before Skyrim reads the save.
			Portal::RemoteCell::UnloadDetachedExteriors();
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
			Portal::StreetReload::FinishLoad(a_msg->data != nullptr);
			FrameHooks::loadingSave = false;
			if (!a_msg->data) {
				logger::warn("save: Skyrim reported a failed load");
				break;
			}
			LogSaveState("loaded");
			Probe::DumpWorldState("game loaded");
			Render::Backend::ReportPatchMismatch();
			break;
		case SKSE::MessagingInterface::kNewGame:
			Portal::StreetReload::FinishLoad(false);
			FrameHooks::loadingSave = false;
			Probe::DumpWorldState("game loaded");
			Render::Backend::ReportPatchMismatch();
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
    if (!Accept(a_skse)) return false;
    auto fileVersion=a_skse->RuntimeVersion();
    fileVersion[3]=0;
    if (fileVersion!=REL::Module::get().version()) return false;
    SKSE::Init(a_skse);

	spdlog::default_logger()->flush_on(spdlog::level::warn);
	spdlog::flush_every(std::chrono::seconds(1));
	// First, before anything can refuse to load: a user's log is useless without the game build it
	// came from, since hook sites and struct offsets differ per build.
	// SKSE::Init has already written the plugin's own version.
	logger::info("Skyrim {} ({}), SKSE {}", REL::Module::get().version().string("."), REL::Module::IsAE() ? "AE" : "SE",
		REL::Version::unpack(a_skse->SKSEVersion()).string("."));
	// Hold Shaders change: the windows are a choice. Off (the default) nothing is hooked or changed,
	// before the trampoline is even taken; the DLL only says so in its log. Nothing of this plugin
	// is ever written into a save (no co-save records, no plugin), so it can be switched on or off
	// on a running game.
	const auto settings = Paths::PluginDirectory() / "HoldWindows.ini";
	if (::GetPrivateProfileIntW(L"General", L"bEnabled", 0, settings.c_str()) == 0) {
		logger::info("Hold Windows is off ([General] bEnabled=0 in {}): nothing hooked", Paths::Utf8(settings));
		return true;
	}
	SKSE::AllocTrampoline(2048);
	logger::info("Hold Windows | live windows for Hold Shaders, from Windows NG 1.1.2 by Ckw25");
	logger::info("{} {} loaded", SKSE::GetPluginName(), SKSE::GetPluginVersion().string());

	return SKSE::GetMessagingInterface()->RegisterListener(OnSKSEMessage);
}
