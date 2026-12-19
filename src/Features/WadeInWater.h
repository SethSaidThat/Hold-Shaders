#pragma once

// Wade In Water: characters slow down as they walk into water, deeper means slower.
// Code based on Wade In Water Redone by doodlum (https://github.com/doodlum/skyrim-wade-in-water), used under the MIT License,
// Copyright (c) 2022 Tim; the licence text ships with the add-on. The idea and the default numbers are from Loki's Wade In Water.
// Unlike both, it needs no plugin and no spells: the numbers are settings here, and nothing goes into a save.
struct WadeInWater : Feature
{
public:
	virtual inline std::string GetName() override { return "Wade In Water"; }
	virtual std::string GetDisplayName() override { return T("feature.wade_in_water.name", "Wade In Water"); }
	virtual inline std::string GetShortName() override { return "WadeInWater"; }
	virtual std::string_view GetCategory() const override { return FeatureCategories::kWater; }
	virtual inline std::string GetFeatureModLink() override { return "https://modholdmods.com/m/5599"; }
	virtual std::pair<std::string, std::vector<std::string>> GetFeatureSummary() override
	{
		return { T("feature.wade_in_water.description", "Characters slow down as they walk into water. The deeper they stand, the slower they go."),
			{ T("feature.wade_in_water.key_feature_1", "Smooth from dry land to swimming, without sudden jumps"),
				T("feature.wade_in_water.key_feature_2", "Works on you, or on everyone"),
				T("feature.wade_in_water.key_feature_3", "Your own speed for ankle-deep, waist-deep and swimming"),
				T("feature.wade_in_water.key_feature_4", "No plugin, and nothing is stored in your save") } };
	};

	struct Settings
	{
		bool Enabled = true;
		bool PlayerOnly = false;
		float AnkleSlowdown = 35.0f;
		float WaistSlowdown = 50.0f;
		float SwimSlowdown = 30.0f;
	} settings;

	/** @brief Draws on/off, player only, and the three slowdown sliders. */
	virtual void DrawSettings() override;
	virtual void LoadSettings(json& o_json) override;
	virtual void SaveSettings(json& o_json) override;
	virtual void RestoreDefaultSettings() override;

	/** @brief Installs the movement speed hook, only when the game's code there is what we expect. */
	virtual void PostPostLoad() override;
	/** @brief Stays off when Loki's Wade In Water is in the game, so nobody is slowed twice. */
	virtual void DataLoaded() override;

	/** @brief Share of the normal speed left at this depth: 0 = dry, 1 = fully under water. */
	static float GetSpeedMultiplier(const Settings& a_settings, float a_submerged);

private:
	enum class Status : std::uint8_t
	{
		kWaiting,
		kReady,
		kOtherMod,
		kUnsupported
	};

	float GetSpeedMultiplier(RE::Actor* a_actor) const;

	std::atomic<Status> status = Status::kWaiting;

	/** @brief The game reads an actor's scale here and multiplies all its movement speeds with it. */
	struct Actor_GetMovementScale
	{
		static float thunk(RE::Actor* a_actor);
		static inline REL::Relocation<decltype(thunk)> func;
	};
};
