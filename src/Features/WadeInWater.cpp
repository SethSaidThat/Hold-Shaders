#include "WadeInWater.h"

#include "../I18n/I18n.h"
#include "Globals.h"
#include "Utils/MathUtils.h"
#include "Utils/Serialize.h"

#define I18N_KEY_PREFIX "feature.wade_in_water."

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
	WadeInWater::Settings,
	Enabled,
	PlayerOnly,
	AnkleSlowdown,
	WaistSlowdown,
	SwimSlowdown)

namespace
{
	// How much of an actor is under water (0 to 1), from Wade In Water Redone
	constexpr float kAnkleDepth = 0.2f;
	constexpr float kWaistDepth = 0.69f;
	constexpr float kSwimDepth = 0.79f;
	constexpr float kMaxSlowdown = 90.0f;
}

float WadeInWater::GetSpeedMultiplier(const Settings& a_settings, float a_submerged)
{
	// Written so that a NaN depth counts as dry land
	if (!(a_submerged > 0.0f))
		return 1.0f;

	float slowdown;
	if (a_submerged < kAnkleDepth)
		slowdown = std::lerp(0.0f, a_settings.AnkleSlowdown, a_submerged / kAnkleDepth);
	else if (a_submerged < kWaistDepth)
		slowdown = std::lerp(a_settings.AnkleSlowdown, a_settings.WaistSlowdown, (a_submerged - kAnkleDepth) / (kWaistDepth - kAnkleDepth));
	else if (a_submerged < kSwimDepth)
		slowdown = std::lerp(a_settings.WaistSlowdown, a_settings.SwimSlowdown, (a_submerged - kWaistDepth) / (kSwimDepth - kWaistDepth));
	else
		slowdown = a_settings.SwimSlowdown;

	return 1.0f - std::clamp(slowdown, 0.0f, kMaxSlowdown) / 100.0f;
}

float WadeInWater::GetSpeedMultiplier(RE::Actor* a_actor) const
{
	if (!settings.Enabled || status != Status::kReady || !a_actor)
		return 1.0f;
	if (settings.PlayerOnly && !a_actor->IsPlayerRef())
		return 1.0f;

	// Fish and other creatures that only swim are at home in the water
	if (const auto race = a_actor->GetRace()) {
		using Flag = RE::RACE_DATA::Flag;
		if (race->data.flags.any(Flag::kSwims) && race->data.flags.none(Flag::kWalks))
			return 1.0f;
	}

	return GetSpeedMultiplier(settings, a_actor->GetSubmergedLevel(a_actor->GetPositionZ(), a_actor->GetParentCell()));
}

float WadeInWater::Actor_GetMovementScale::thunk(RE::Actor* a_actor)
{
	return func(a_actor) * globals::features::wadeInWater.GetSpeedMultiplier(a_actor);
}

void WadeInWater::PostPostLoad()
{
	if (REL::Module::IsVR()) {
		status = Status::kUnsupported;
		logger::info("[Wade In Water] Not available in Skyrim VR");
		return;
	}

	const auto address = REL::RelocationID(37013, 37943).address() + REL::Relocate(0x1A, 0x51);
	if (*reinterpret_cast<const std::uint8_t*>(address) != 0xE8) {
		status = Status::kUnsupported;
		logger::error("[Wade In Water] The movement code of this game version is not what we expect. It stays off");
		return;
	}

	stl::write_thunk_call<Actor_GetMovementScale>(address);
	logger::info("[Wade In Water] Installed movement speed hook");
}

void WadeInWater::DataLoaded()
{
	if (status == Status::kUnsupported)
		return;

	const auto dataHandler = RE::TESDataHandler::GetSingleton();
	const bool otherPlugin = dataHandler && (dataHandler->LookupLoadedModByName("WadeInWater.esp") || dataHandler->LookupLoadedLightModByName("WadeInWater.esp"));
	const bool otherDll = GetModuleHandleW(L"WadeInWater.dll") || GetModuleHandleW(L"WadeInWaterRedone.dll");
	if (otherPlugin || otherDll) {
		status = Status::kOtherMod;
		logger::warn("[Wade In Water] Loki's Wade In Water or Wade In Water Redone is in this game ({}). Ours stays off, so nobody is slowed twice", otherPlugin ? "WadeInWater.esp" : "its DLL");
		return;
	}

	status = Status::kReady;
	logger::info("[Wade In Water] Ready: {}, {}, ankle {}%, waist {}%, swimming {}%", settings.Enabled ? "on" : "off", settings.PlayerOnly ? "player only" : "everyone",
		settings.AnkleSlowdown, settings.WaistSlowdown, settings.SwimSlowdown);
}

void WadeInWater::DrawSettings()
{
	const auto current = status.load();
	if (current == Status::kOtherMod)
		ImGui::TextWrapped("%s", T(TKEY("other_mod"), "Another Wade In Water mod is in your game, so this one stays off and nobody is slowed twice. Remove the other one to use it."));
	else if (current == Status::kUnsupported)
		ImGui::TextWrapped("%s", T(TKEY("unsupported"), "This does not work with your game version, so it stays off."));

	ImGui::BeginDisabled(current == Status::kOtherMod || current == Status::kUnsupported);

	ImGui::Checkbox(T(TKEY("enabled"), "Slow down in water"), &settings.Enabled);
	if (auto _tt = Util::HoverTooltipWrapper()) {
		ImGui::Text("%s", T(TKEY("enabled_tooltip"), "Characters walk and run slower in water, depending on how deep they stand.\n"));
	}
	ImGui::Checkbox(T(TKEY("player_only"), "Only me"), &settings.PlayerOnly);
	if (auto _tt = Util::HoverTooltipWrapper()) {
		ImGui::Text("%s", T(TKEY("player_only_tooltip"),
							  "On: only your own character slows down.\n"
							  "Off: followers, enemies and animals slow down too. Fish never do.\n"));
	}
	ImGui::SliderFloat(T(TKEY("ankle"), "Slower at ankle depth"), &settings.AnkleSlowdown, 0.0f, kMaxSlowdown, "%.0f%%", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SliderFloat(T(TKEY("waist"), "Slower at waist depth"), &settings.WaistSlowdown, 0.0f, kMaxSlowdown, "%.0f%%", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SliderFloat(T(TKEY("swim"), "Slower when swimming"), &settings.SwimSlowdown, 0.0f, kMaxSlowdown, "%.0f%%", ImGuiSliderFlags_AlwaysClamp);
	if (auto _tt = Util::HoverTooltipWrapper()) {
		ImGui::Text("%s", T(TKEY("slowdown_tooltip"), "0% is normal speed. 50% is half the speed.\n"));
	}

	ImGui::EndDisabled();
}

void WadeInWater::LoadSettings(json& o_json)
{
	settings = o_json;
	const Settings defaults{};
	settings.AnkleSlowdown = Util::ClampFinite(settings.AnkleSlowdown, defaults.AnkleSlowdown, 0.0f, kMaxSlowdown);
	settings.WaistSlowdown = Util::ClampFinite(settings.WaistSlowdown, defaults.WaistSlowdown, 0.0f, kMaxSlowdown);
	settings.SwimSlowdown = Util::ClampFinite(settings.SwimSlowdown, defaults.SwimSlowdown, 0.0f, kMaxSlowdown);
}

void WadeInWater::SaveSettings(json& o_json)
{
	o_json = settings;
}

void WadeInWater::RestoreDefaultSettings()
{
	settings = {};
}
