#pragma once

#include "Buffer.h"

// Character Light Limiter: a port of Icyspring's Community Shaders 2.0.3 build (Nexus 202256, GPL-3.0-or-later with the
// Community Shaders exceptions) into Hold Shaders. A soft-knee cap on the direct light that reaches characters' skin, hair and
// eyes (and, by setting, other skinned meshes), so faces and outfits are not blown out next to bright lights. The shader part is
// in Lighting.hlsl (CHARACTER_LIGHT_LIMITER); settings reach it through SharedData::characterLightLimiterSettings.
struct CharacterLightLimiter : Feature
{
public:
	virtual inline std::string GetName() override { return "Character Light Limiter"; }
	virtual std::string GetDisplayName() override { return T("feature.character_light_limiter.name", "Character Light Limiter"); }
	virtual inline std::string GetShortName() override { return "CharacterLightLimiter"; }
	virtual inline std::string_view GetShaderDefineName() override { return "CHARACTER_LIGHT_LIMITER"; }
	virtual std::string_view GetCategory() const override { return FeatureCategories::kCharacters; }
	virtual std::pair<std::string, std::vector<std::string>> GetFeatureSummary() override
	{
		return { T("feature.character_light_limiter.description", "Stops characters' faces, skin, hair and outfits from blowing out to white under bright lights, by smoothly compressing only the strongest direct light. Ambient light, shadows, glow and the rest of the scene are untouched."),
			{ T("feature.character_light_limiter.key_feature_1", "Smooth soft-knee compression instead of a hard clip"),
				T("feature.character_light_limiter.key_feature_2", "Direct light only: ambient, glow, exposure and bloom stay as they are"),
				T("feature.character_light_limiter.key_feature_3", "Skin, hair and eyes, with an option for clothing, armour and creatures"),
				T("feature.character_light_limiter.key_feature_4", "Live sliders, compare on and off at the same camera angle") } };
	};

	/** @brief Returns true only for the Lighting shader type. */
	virtual bool HasShaderDefine(RE::BSShader::Type shaderType) override { return shaderType == RE::BSShader::Type::Lighting; };

	// Its page on Modhold (requirements on Modhold first): the Hold Shaders port of the feature.
	virtual inline std::string GetFeatureModLink() override { return "https://modholdmods.com/m/5310"; }

	struct alignas(16) Settings
	{
		uint Enabled = true;
		float MaxDirect = 2.5f;
		float KneeRatio = 0.7f;
		uint IncludeSkinned = true;
	} settings;
	STATIC_ASSERT_ALIGNAS_16(Settings);
	static_assert(sizeof(Settings) == 16);

	/** @brief Draws the ImGui sliders: on/off, direct light limit, compression start, other skinned meshes. */
	virtual void DrawSettings() override;

	virtual void LoadSettings(json& o_json) override;
	virtual void SaveSettings(json& o_json) override;
	virtual void RestoreDefaultSettings() override;
};
