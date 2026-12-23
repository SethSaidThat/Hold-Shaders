#include "Portal/WeatherSounds.h"

#include "Hooks.h"
#include "Portal/DoorwayExposure.h"
#include "Portal/PortalManager.h"
#include "Portal/RemoteCell.h"
#include "Portal/RoomSpeech.h"
#include "Portal/StreetWeather.h"

namespace Portal::WeatherSounds
{
	namespace
	{
		struct QuietLine
		{
			RE::ActorHandle actor;
			std::uint32_t   id;
		};
		std::vector<QuietLine> quiet;

		// Voice lines must finish normally so scenes, subtitles and topic
		// callbacks keep advancing. Never stop a sound or change the mixer.
		template <class F>
		void VisitLines(RE::Actor* a_actor, F&& a_visit)
		{
			if (auto* process = a_actor->GetActorRuntimeData().currentProcess; process && process->high) {
				for (auto& line : process->high->soundHandles) {
					if (line.soundID != RE::BSSoundHandle::kInvalidID) {
						a_visit(line);
					}
				}
			}
			if (auto* say = a_actor->extraList.GetByType<RE::ExtraSayToTopicInfo>()) {
				a_visit(say->sound);
			}
		}

		struct Loop
		{
			RE::FormID        sound;
			RE::BSSoundHandle handle;
			float             volume;
		};
		// A weather has a rain loop or a few; while the weather changes, both weathers'.
		std::vector<Loop> loops;
		float             heard = 0.0f;  // how much of the outdoors' rain reaches the player, as last worked out

		// Full in the doorway, gone this far into the room.
		constexpr float kNear = 64.0f;
		constexpr float kFar = 1200.0f;
		// Walking out, the sky starts the outdoors' weather sounds fading in over a second (Sky::SetMode,
		// then its sound update: SkySound's fade-in play); the doorway's fade out as long, so the rain
		// carries on.
		constexpr std::uint16_t kHandOverMs = 1000;
		// As the sky builds its weather sounds (ID 26264).
		constexpr std::uint32_t kSoundFlags = 0x80A;

		// The sky's sound update (ID 26235) sets each weather sound's volume with this (ID 26217,
		// `(SkySound*, float)`): it builds the sound if it has none, fades it in when it starts and
		// sets the volume when it changed. An interior given the sky's dome for the street merged into
		// it (Manager::SkyDomeLent) has its sounds added with the dome: without them it would have
		// none, and the outdoor rain played all through it where its sound has no conditions.
		// Redirected at the update's two calls of it, its only callers, not at its start: a user's
		// game had another mod's detour there, and our check of its first bytes stopped the game.
		// A call already redirected by another mod is chained to (Hooks::RequireCall).
		template <int I>
		struct SkySoundVolumeHook
		{
			static void Thunk(void* a_skySound, float a_volume)
			{
				func(a_skySound, Manager::SkyDomeLent() ? 0.0f : a_volume);
			}

			static void Install(std::ptrdiff_t a_se, std::ptrdiff_t a_ae)
			{
				REL::Relocation<std::uintptr_t> site{ REL::RelocationID(25688, 26235), REL::Relocate(a_se, a_ae) };
				Hooks::RequireCall(site.address(), REL::RelocationID(25674, 26217), "weather sounds: sky sound volume");
				func = SKSE::GetTrampoline().write_call<5>(site.address(), Thunk);
			}
			static inline REL::Relocation<decltype(Thunk)> func;
		};

		// As the sky's sound update has it (ID 26235), with its constants: the weather changed to
		// brings its rain in over the part of the change after its precipitation's begin, the
		// weather changed from takes its rain away by its precipitation's end.
		float RainAmount(const RE::Sky* a_sky, const RE::TESWeather* a_weather)
		{
			constexpr float kPerStep = 0.0039176475f;  // a little under 1/255: a begin of 255 doesn't divide by 0
			const float     pct = a_sky->currentWeatherPct;
			if (a_weather == a_sky->currentWeather) {
				const float begin = a_weather->data.precipitationBeginFadeIn * kPerStep;
				return pct >= begin ? (pct - begin) / (1.0f - begin) : 0.0f;
			}
			const float end = a_weather->data.precipitationEndFadeOut * kPerStep + 0.001f;
			return pct < end ? 1.0f - pct / end : 0.0f;
		}

		// A weather's sound can be a compound one too, which has no conditions of its own.
		RE::BGSStandardSoundDef* Standard(RE::BGSSoundDescriptorForm* a_sound)
		{
			return skyrim_cast<RE::BGSStandardSoundDef*>(a_sound->soundDescriptor);
		}

		// The sound plays where the door outside stands: an outdoor rain is kept to IsInInterior == 0.
		bool HeardOutside(RE::BGSSoundDescriptorForm* a_sound, RE::TESObjectREFR* a_outside)
		{
			auto* standard = Standard(a_sound);
			return !standard || !standard->conditions || standard->conditions->IsTrue(a_outside, a_outside);
		}

		// The engine judges a sound's conditions on the player when it builds the sound (the standard
		// sound's DoResolve, from GetSoundHandle), and only then. Judged on the door outside already,
		// they are left out of the build: no other thread builds a weather's sounds, only the sky's
		// update on this one.
		bool Build(RE::BSSoundHandle& a_handle, RE::BGSSoundDescriptorForm* a_sound)
		{
			auto*      standard = Standard(a_sound);
			auto*      kept = standard ? std::exchange(standard->conditions, nullptr) : nullptr;
			const bool built = RE::BSAudioManager::GetSingleton()->GetSoundHandle(a_handle, a_sound, kSoundFlags);
			if (standard) {
				standard->conditions = kept;
			}
			return built;
		}

		float Heard(const std::optional<Manager::OutdoorsDoorway>& a_doorway)
		{
			if (!a_doorway) {
				return 0.0f;
			}
			const float distance = RE::PlayerCharacter::GetSingleton()->GetPosition().GetDistance(a_doorway->center);
			const float closeness = 1.0f - std::clamp((distance - kNear) / (kFar - kNear), 0.0f, 1.0f);
			// Squared: loud at the opening, falling quickly away from it and lingering faintly further in.
			return a_doorway->open * closeness * closeness;
		}
	}

	void Install()
	{
		// The same offsets in all AE builds (read off 1.6.353, 1.6.1170 and 1.7.104).
		SkySoundVolumeHook<0>::Install(0x415, 0x406);
		SkySoundVolumeHook<1>::Install(0x557, 0x53E);
	}

	void ForgetSpeech()
	{
		// A reload can reuse both the speaker and sound identifiers.
		quiet.clear();
	}

	void UpdateSpeech(RE::TESObjectCELL* a_here, const std::vector<RemoteCell>& a_rooms)
	{
		const auto listener = a_here && a_here->IsInteriorCell() ? a_here->GetFormID() : 0;
		if (quiet.empty() && (!listener || a_rooms.empty())) {
			return;
		}
		const auto separate = [&](RE::Actor* actor) {
			auto* cell = actor->GetParentCell();
			return listener && cell && cell != a_here && cell->IsInteriorCell() && cell->IsAttached() &&
			       std::ranges::any_of(a_rooms, [&](const RemoteCell& room) {
				       return room.Cell() == cell && RoomSpeech::SeparateRoom(listener, cell->GetFormID(),
				           room.keptBehind, room.Paused(), room.merged);
			       });
		};
		const auto* topics = RE::MenuTopicManager::GetSingleton();
		const auto conversing = [&](RE::Actor* actor) {
			return topics && topics->menuOpen && topics->speaker.get().get() == actor;
		};
		// Restore only an active line still owned by this same speaker.
		// A replacement line gets its own sound ID and starts at normal gain.
		std::erase_if(quiet, [&](const QuietLine& entry) {
			auto actor = entry.actor.get();
			bool keep = false;
			if (actor) {
				VisitLines(actor.get(), [&](RE::BSSoundHandle& line) {
					if (line.soundID != entry.id || !line.IsValid() || !line.IsPlaying()) {
						return;
					}
					if (RoomSpeech::Change(separate(actor.get()), conversing(actor.get()), true, true) == RoomSpeech::Action::restore) {
						keep = !line.SetVolume(1.f);
						if (!keep && DoorwayExposure::traceLight.load(std::memory_order_relaxed)) {
							logger::info("portal: restored speech actor {:08X} sound {:08X}", actor->GetFormID(), line.soundID);
						}
					} else {
						keep = true;
					}
				});
			}
			return !keep;
		});
		auto* lists = RE::ProcessLists::GetSingleton();
		if (!listener || a_rooms.empty() || !lists) {
			return;
		}
		for (const auto& handle : lists->highActorHandles) {
			auto actor = handle.get();
			if (!actor || actor->IsPlayerRef() || !separate(actor.get()) || conversing(actor.get())) {
				continue;
			}
			VisitLines(actor.get(), [&](RE::BSSoundHandle& line) {
				const bool tracked = std::ranges::any_of(quiet, [&](const QuietLine& entry) {
					return entry.actor == handle && entry.id == line.soundID;
				});
				if (RoomSpeech::Change(true, false, line.IsValid() && line.IsPlaying(), tracked) == RoomSpeech::Action::quiet && line.SetVolume(0.f)) {
					quiet.push_back({ handle, line.soundID });
					if (DoorwayExposure::traceLight.load(std::memory_order_relaxed)) {
						logger::info("portal: quiet speech in parked room {:08X} actor {:08X} sound {:08X} listener room {:08X}",
							actor->GetParentCell()->GetFormID(), actor->GetFormID(), line.soundID, listener);
					}
				}
			});
		}
	}

	void Update()
	{
		auto*      sky = RE::Sky::GetSingleton();
		const auto doorway = Manager::DoorwayToOutdoors();
		heard = Heard(doorway);
		struct Wanted
		{
			RE::BGSSoundDescriptorForm* sound;
			float                       volume;
		};
		std::vector<Wanted> wanted;
		if (heard > 0.0f) {
			for (auto* weather : { sky->currentWeather, sky->lastWeather != sky->currentWeather ? sky->lastWeather : nullptr }) {
				if (!weather) {
					continue;
				}
				const float amount = RainAmount(sky, weather);
				// The street's rain, also where a mod has put a weather of its own in the sky indoors.
				for (const auto* entry : StreetWeather::Outdoor(weather)->sounds) {
					auto* sound = RE::TESForm::LookupByID<RE::BGSSoundDescriptorForm>(entry->soundFormID);
					if (entry->type != RE::TESWeather::SoundType::kPrecip || !sound || !HeardOutside(sound, doorway->outside)) {
						continue;
					}
					// The same loop in both weathers plays once, as loud as the louder (the sky's way).
					auto it = std::ranges::find(wanted, sound, &Wanted::sound);
					if (it == wanted.end()) {
						it = wanted.insert(wanted.end(), { sound, 0.0f });
					}
					it->volume = std::max(it->volume, amount * heard);
				}
			}
		}
		std::erase_if(loops, [&](Loop& a_loop) {
			const auto it = std::ranges::find(wanted, a_loop.sound, [](const Wanted& a_wanted) { return a_wanted.sound->GetFormID(); });
			if (it != wanted.end() && it->volume > 0.0f && a_loop.handle.IsValid()) {
				return false;
			}
			a_loop.handle.FadeOutAndRelease(kHandOverMs);
			return true;
		});
		for (const auto& [sound, volume] : wanted) {
			if (volume <= 0.0f) {
				continue;
			}
			auto it = std::ranges::find(loops, sound->GetFormID(), &Loop::sound);
			if (it == loops.end()) {
				RE::BSSoundHandle handle;
				if (!Build(handle, sound)) {
					continue;
				}
				it = loops.insert(loops.end(), Loop{ sound->GetFormID(), handle, -1.0f });
			}
			if (it->volume != volume) {
				it->handle.SetVolume(volume);
				it->volume = volume;
			}
			if (!it->handle.IsPlaying()) {
				it->handle.Play();
			}
		}
	}

	json Describe()
	{
		json playing = json::array();
		for (const auto& loop : loops) {
			playing.push_back(std::format("{:08X} volume {:.2f} playing {}", loop.sound, loop.volume, loop.handle.IsPlaying()));
		}
		return { { "heard", heard }, { "skyDomeLent", Manager::SkyDomeLent() }, { "loops", playing } };
	}
}
