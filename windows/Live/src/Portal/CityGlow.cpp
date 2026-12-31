// SPDX-License-Identifier: GPL-3.0-or-later
#include "Portal/CityGlow.h"

namespace Portal::CityGlow
{
	namespace
	{
		bool HasScript(RE::FormID a_switch)
		{
			auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(a_switch);
			auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
			if (!ref || !policy) return false;
			const auto handle = policy->GetHandleForObject(static_cast<RE::VMTypeID>(RE::FormType::Reference), ref);
			RE::BSTSmartPointer<RE::BSScript::Object> object;
			return handle != policy->EmptyHandle() && vm->FindBoundObject(handle, "cityLightsControlSCRIPT", object) && object;
		}

		State Read()
		{
			State state;
			if (const auto* glow = RE::TESForm::LookupByID<RE::TESObjectREFR>(kGlow)) {
				state.found = true;
				state.on = !glow->IsDisabled() && !glow->IsDeleted();
				state.drawn = glow->Get3D() != nullptr;
			}
			if (const auto* player = RE::PlayerCharacter::GetSingleton()) {
				if (const auto* cell = player->GetParentCell()) {
					state.cell = cell->GetFormID();
					const auto* world = cell->IsExteriorCell() ? cell->GetRuntimeData().worldSpace : nullptr;
					state.world = world ? world->GetFormID() : 0;
				}
			}
			state.streetScript = HasScript(kStreet);
			state.palaceScript = HasScript(kPalace);
			return state;
		}

		bool Quitting()
		{
			const auto* main = RE::Main::GetSingleton();
			return !main || main->GetRuntimeData().quitGame;
		}

		class Sink final : public RE::BSTEventSink<RE::TESCellAttachDetachEvent>, public RE::BSTEventSink<RE::TESObjectLoadedEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESCellAttachDetachEvent* a_event, RE::BSTEventSource<RE::TESCellAttachDetachEvent>*) override
			{
				if (a_event && a_event->reference && IsSwitch(a_event->reference->GetFormID()) && !Quitting()) {
					// The script runs later: this is the glow as it was before it.
					logger::info("city glow: {} switch {}; {}", a_event->reference->GetFormID() == kStreet ? "the street's" : "the palace's",
						a_event->attached ? "attached (its script turns the glow off)" : "detached (its script turns the glow on)", Describe(Read()));
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				if (a_event && a_event->formID == kGlow && !Quitting()) {
					logger::info("city glow: its model {}; {}", a_event->loaded ? "loaded" : "taken away", Describe(Read()));
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		} sink;
	}

	void Install()
	{
		if (auto* sources = RE::ScriptEventSourceHolder::GetSingleton()) {
			sources->AddEventSink<RE::TESCellAttachDetachEvent>(&sink);
			sources->AddEventSink<RE::TESObjectLoadedEvent>(&sink);
		}
	}

	std::string StillOn()
	{
		const auto state = Read();
		return Wrong(state) ? "city glow: still on with the player in the city; " + Describe(state) : std::string{};
	}
}
