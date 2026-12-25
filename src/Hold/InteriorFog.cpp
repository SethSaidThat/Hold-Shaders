#include "InteriorFog.h"

#include <cctype>

// Which interiors are buildings:
//  1. the cell's own location has a cave/dungeon type -> keep the fog; a building type (house, inn, store, castle, temple, jail,
//     barracks, guild, dwelling, farm, ship, stronghold, cemetery) -> fog off
//  2. a parent location has a cave/dungeon type -> keep the fog
//  3. the cell's name says what it is (cave words keep the fog, building words turn it off)
//  4. a parent location is a city/town/settlement -> fog off
//  5. no answer -> keep the fog
// Sewers, the Ratway, the Ragged Flagon's Cistern and the Dark Brotherhood sanctuaries always keep their fog (underground).
// Fog off = fog starts at 100000 units (past any room) with its strength capped at 0, and the cell stops taking fog near/far/max
// from its lighting template. Light, colours and everything else stay as the cell and its template set them.
// Setting: Data\SKSE\Plugins\CommunityShaders\HoldShaders.ini, [Interior Fog] bFogOffInBuildings (default 1).
namespace HoldInteriorFog
{
	namespace
	{
		constexpr std::array kCaveTypes{ "LocTypeDungeon"sv, "LocTypeCave"sv, "LocTypeMine"sv, "LocTypeNordicRuin"sv, "LocTypeDraugrCrypt"sv,
			"LocTypeFalmerHive"sv, "LocTypeDwarvenAutomatons"sv, "LocTypeAnimalDen"sv, "LocTypeVampireLair"sv, "LocTypeWarlockLair"sv,
			"LocTypeHagravenNest"sv, "LocTypeForswornCamp"sv, "LocTypeGiantCamp"sv, "LocTypeDragonPriestLair"sv, "LocTypeSprigganGrove"sv,
			"LocTypeBanditCamp"sv, "LocTypeMilitaryFort"sv, "LocTypeClearable"sv, "LocTypeDragonLair"sv };
		constexpr std::array kBuildingTypes{ "LocTypeHouse"sv, "LocTypePlayerHouse"sv, "LocTypeInn"sv, "LocTypeStore"sv, "LocTypeCastle"sv,
			"LocTypeTemple"sv, "LocTypeJail"sv, "LocTypeBarracks"sv, "LocTypeGuild"sv, "LocTypeDwelling"sv, "LocTypeFarm"sv, "LocTypeShip"sv,
			"LocTypeOrcStronghold"sv, "LocTypeCemetery"sv };
		constexpr std::array kTownTypes{ "LocTypeCity"sv, "LocTypeTown"sv, "LocTypeSettlement"sv, "LocTypeHabitation"sv, "LocTypeHabitationHasInn"sv };

		// A word starting with '=' must be a whole word in the name ("=inn" matches "Inn" but not "Inner Sanctum" or "Skinner");
		// the others match anywhere ("house" also matches "Warehouse"). Same lists as Modhold Core's Interior Fog Off patch.
		constexpr std::array kAlwaysFogWords{ "sewer"sv, "ratway"sv, "cistern"sv, "flagon"sv, "sanctuary"sv };
		constexpr std::array kCaveWords{ "cave"sv, "mine"sv, "barrow"sv, "crypt"sv, "ruin"sv, "dungeon"sv, "tomb"sv, "grotto"sv, "hollow"sv,
			"hive"sv, "lair"sv, "=den"sv, "catacomb"sv, "undercroft"sv, "warrens"sv, "vault"sv, "burrow"sv, "tunnel"sv, "=pass"sv, "chasm"sv,
			"dwemer"sv, "deep"sv, "depths"sv, "shrine"sv, "nest"sv, "hideout"sv, "grove"sv, "cavern"sv, "hole"sv };
		constexpr std::array kBuildingWords{ "house"sv, "home"sv, "=inn"sv, "store"sv, "shop"sv, "hall"sv, "castle"sv, "keep"sv, "palace"sv,
			"temple"sv, "tavern"sv, "barracks"sv, "jail"sv, "prison"sv, "=hut"sv, "shack"sv, "lodge"sv, "cottage"sv, "manor"sv, "mill"sv,
			"farm"sv, "smith"sv, "forge"sv, "bakery"sv, "stable"sv, "warehouse"sv, "guild"sv, "college"sv, "longhouse"sv, "chapel"sv,
			"mansion"sv, "estate"sv, "residence"sv, "quarters"sv, "tower"sv, "bathhouse"sv, "bunkhouse"sv, "cabin"sv, "library"sv,
			"museum"sv, "=shed"sv, "=pub"sv, "meadery"sv, "brewery"sv, "apothecary"sv, "alchemist"sv };

		bool HasWord(const std::string& a_lower, std::string_view a_word)
		{
			const bool whole = !a_word.empty() && a_word.front() == '=';
			if (whole)
				a_word.remove_prefix(1);
			for (auto pos = a_lower.find(a_word); pos != std::string::npos; pos = a_lower.find(a_word, pos + 1)) {
				if (!whole)
					return true;
				const auto end = pos + a_word.size();
				const bool startOk = pos == 0 || !std::isalpha(static_cast<unsigned char>(a_lower[pos - 1]));
				const bool endOk = end >= a_lower.size() || !std::isalpha(static_cast<unsigned char>(a_lower[end]));
				if (startOk && endOk)
					return true;
			}
			return false;
		}

		template <std::size_t N>
		bool AnyWord(const std::string& a_lower, const std::array<std::string_view, N>& a_words)
		{
			for (auto w : a_words)
				if (HasWord(a_lower, w))
					return true;
			return false;
		}

		template <std::size_t N>
		bool AnyType(const RE::BGSLocation* a_loc, const std::array<std::string_view, N>& a_types)
		{
			for (auto t : a_types)
				if (a_loc->HasKeywordString(t))
					return true;
			return false;
		}

		enum class Rule
		{
			kKeepAlways,
			kKeepOwnLocation,
			kKeepParentLocation,
			kKeepName,
			kKeepNoAnswer,
			kOffOwnLocation,
			kOffName,
			kOffTown
		};

		Rule Classify(RE::TESObjectCELL* a_cell)
		{
			std::string name = a_cell->GetFullName() ? a_cell->GetFullName() : "";
			std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (AnyWord(name, kAlwaysFogWords))
				return Rule::kKeepAlways;

			std::vector<const RE::BGSLocation*> chain;  // the cell's location, then its parents (at most 4)
			for (auto* loc = a_cell->GetLocation(); loc && chain.size() < 4; loc = loc->parentLoc)
				chain.push_back(loc);

			if (!chain.empty()) {
				if (AnyType(chain.front(), kCaveTypes))
					return Rule::kKeepOwnLocation;
				if (AnyType(chain.front(), kBuildingTypes))
					return Rule::kOffOwnLocation;
				for (std::size_t i = 1; i < chain.size(); ++i)
					if (AnyType(chain[i], kCaveTypes))
						return Rule::kKeepParentLocation;
			}
			const bool caveWord = AnyWord(name, kCaveWords), buildingWord = AnyWord(name, kBuildingWords);
			if (caveWord && !buildingWord)
				return Rule::kKeepName;
			if (buildingWord && !caveWord)
				return Rule::kOffName;
			for (std::size_t i = 1; i < chain.size(); ++i)
				if (AnyType(chain[i], kTownTypes))
					return Rule::kOffTown;
			return Rule::kKeepNoAnswer;
		}

		bool FogOffInBuildings()
		{
			CSimpleIniA ini;
			ini.SetUnicode();
			if (ini.LoadFile(L"Data\\SKSE\\Plugins\\CommunityShaders\\HoldShaders.ini") < 0)
				return true;  // no file: the default
			return ini.GetBoolValue("Interior Fog", "bFogOffInBuildings", true);
		}

		// Runtime proof (Modder 2): the first three building interiors the player enters log the fog values the cell holds then,
		// so a real log shows whether the engine kept the changed values (100000 / 150000 / 0, fog inherit bits clear).
		std::unordered_set<RE::FormID> changedCells;

		class CellCheck : public RE::BSTEventSink<RE::BGSActorCellEvent>
		{
		public:
			static CellCheck* Get()
			{
				static CellCheck sink;
				return &sink;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::BGSActorCellEvent* a_event, RE::BSTEventSource<RE::BGSActorCellEvent>*) override
			{
				if (a_event && logged < 3 && changedCells.contains(a_event->cellID)) {
					if (auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(a_event->cellID); cell && cell->IsInteriorCell()) {
						if (auto* light = cell->GetLighting(); light && seen.insert(a_event->cellID).second) {
							++logged;
							logger::info("Interior fog check: {} ({:08X}) fogNear {} fogFar {} fogClamp {} inherit 0x{:X}",
								cell->GetFullName() ? cell->GetFullName() : "", a_event->cellID, light->fogNear, light->fogFar,
								light->fogClamp, light->lightingTemplateInheritanceFlags.underlying());
						}
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}

		private:
			int logged = 0;
			std::unordered_set<RE::FormID> seen;
		};
	}

	void Apply()
	{
		if (!FogOffInBuildings()) {
			logger::info("Interior fog: left as the game sets it (HoldShaders.ini [Interior Fog] bFogOffInBuildings=0)");
			return;
		}
		auto* data = RE::TESDataHandler::GetSingleton();
		if (!data) {
			logger::warn("Interior fog: no data handler, nothing changed");
			return;
		}
		using Inherit = RE::INTERIOR_DATA::Inherit;
		std::array<std::uint32_t, 8> counts{};
		std::uint32_t noLighting = 0;
		for (auto* cell : data->interiorCells) {
			if (!cell || !cell->IsInteriorCell())
				continue;
			auto* light = cell->GetLighting();
			if (!light) {
				++noLighting;
				continue;
			}
			const auto rule = Classify(cell);
			++counts[static_cast<std::size_t>(rule)];
			if (rule != Rule::kOffOwnLocation && rule != Rule::kOffName && rule != Rule::kOffTown)
				continue;
			light->fogNear = 100000.0f;
			light->fogFar = 150000.0f;
			light->fogClamp = 0.0f;
			light->lightingTemplateInheritanceFlags.reset(Inherit::kFogNear, Inherit::kFogFar, Inherit::kFogMax);
			changedCells.insert(cell->GetFormID());
		}
		using R = Rule;
		auto c = [&](R r) { return counts[static_cast<std::size_t>(r)]; };
		logger::info("Interior fog: off in {} buildings (own location {}, name {}, town {}); kept in {} (sewer/sanctuary {}, own location {}, parent location {}, name {}, no answer {}); {} without lighting data",
			c(R::kOffOwnLocation) + c(R::kOffName) + c(R::kOffTown), c(R::kOffOwnLocation), c(R::kOffName), c(R::kOffTown),
			c(R::kKeepAlways) + c(R::kKeepOwnLocation) + c(R::kKeepParentLocation) + c(R::kKeepName) + c(R::kKeepNoAnswer),
			c(R::kKeepAlways), c(R::kKeepOwnLocation), c(R::kKeepParentLocation), c(R::kKeepName), c(R::kKeepNoAnswer), noLighting);

		if (auto* player = RE::PlayerCharacter::GetSingleton(); player && !changedCells.empty())
			player->AsBGSActorCellEventSource()->AddEventSink(CellCheck::Get());
	}

	void Refresh()
	{
		// Skyrim 1.7.104 can throw its records away and read them again after data load; the cells then have their own fog again.
		// Every cell is read again or none is, so the first changed cell still there answers for all.
		for (const auto id : changedCells) {
			const auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(id);
			if (!cell || !cell->IsInteriorCell())
				continue;
			const auto* light = const_cast<RE::TESObjectCELL*>(cell)->GetLighting();
			if (!light)
				continue;
			if (light->fogNear == 100000.0f && light->fogClamp == 0.0f)
				return;
			logger::info("Interior fog: the game has read its cells again (data reset), set again");
			Apply();
			return;
		}
	}
}
