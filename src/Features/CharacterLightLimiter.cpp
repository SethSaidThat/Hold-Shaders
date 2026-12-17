#include "CharacterLightLimiter.h"

#include "../I18n/I18n.h"
#include "Utils/MathUtils.h"
#include "Utils/Serialize.h"

#define I18N_KEY_PREFIX "feature.character_light_limiter."

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
	CharacterLightLimiter::Settings,
	Enabled,
	MaxDirect,
	KneeRatio,
	IncludeSkinned)

void CharacterLightLimiter::DrawSettings()
{
	ImGui::Checkbox(T(TKEY("enabled"), "Enable direct light limit"), (bool*)&settings.Enabled);
	if (auto _tt = Util::HoverTooltipWrapper()) {
		ImGui::Text("%s", T(TKEY("enabled_tooltip"),
							  "Turn the limiter on or off at the same camera angle to compare with the original lighting.\n"));
	}
	ImGui::SliderFloat(T(TKEY("max_direct"), "Direct light limit"), &settings.MaxDirect, 0.5f, 10.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
	if (auto _tt = Util::HoverTooltipWrapper()) {
		ImGui::Text("%s", T(TKEY("max_direct_tooltip"),
							  "The highest linear direct light level allowed on character surfaces.\n"));
	}
	ImGui::SliderFloat(T(TKEY("knee_ratio"), "Compression start"), &settings.KneeRatio, 0.0f, 0.99f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
	if (auto _tt = Util::HoverTooltipWrapper()) {
		ImGui::Text("%s", T(TKEY("knee_ratio_tooltip"),
							  "The part of the limit where smooth compression begins.\n"
							  "At a 2.50 limit and 0.70, the roll-off starts at 1.75.\n"));
	}
	ImGui::Checkbox(T(TKEY("include_skinned"), "Include other skinned meshes"), (bool*)&settings.IncludeSkinned);
	if (auto _tt = Util::HoverTooltipWrapper()) {
		ImGui::Text("%s", T(TKEY("include_skinned_tooltip"),
							  "Also limit armour, clothing, creatures and other skinned meshes,\n"
							  "so outfits match the skin under harsh lights.\n"));
	}
}

void CharacterLightLimiter::LoadSettings(json& o_json)
{
	settings = o_json;
	const Settings defaults{};
	settings.MaxDirect = Util::ClampFinite(settings.MaxDirect, defaults.MaxDirect, 0.5f, 10.0f);
	settings.KneeRatio = Util::ClampFinite(settings.KneeRatio, defaults.KneeRatio, 0.0f, 0.99f);
}

void CharacterLightLimiter::SaveSettings(json& o_json)
{
	o_json = settings;
}

void CharacterLightLimiter::RestoreDefaultSettings()
{
	settings = {};
}
