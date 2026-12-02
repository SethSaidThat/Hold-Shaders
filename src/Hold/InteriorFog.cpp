#include "InteriorFog.h"

// Which interiors are buildings:
//  1. the cell's location (and its parent locations) has a cave/dungeon type -> keep the fog
//  2. else it has a building type (house, inn, store, castle, temple, jail, barracks, guild, dwelling, farm, ship, stronghold) -> fog off
//  3. else a parent location is a city/town/settlement -> fog off
//  4. else the cell's name says what it is (cave words keep the fog, building words turn it off); no answer -> keep the fog
// Sewers, the Ratway, the Ragged Flagon's Cistern and the Dark Brotherhood sanctuaries always keep their fog (underground).
// Fog off = fog starts at 100000 units (past any room) with its strength capped at 0, and the cell stops taking fog near/far/max
// from its lighting template. Light, colours and everything else stay as the cell and its template set them.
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
		constexpr std::array kAlwaysFogWords{ "sewer"sv, "ratway"sv, "cistern"sv, "flagon"sv, "sanctuary"sv };
		constexpr std::array kCaveWords{ "cave"sv, "mine"sv, "barrow"sv, "crypt"sv, "ruin"sv, "dungeon"sv, "tomb"sv, "grotto"sv, "hollow"sv,
			"hive"sv, "lair"sv, "catacomb"sv, "undercroft"sv, "vault"sv, "burrow"sv, "tunnel"sv, "cavern"sv, "deep"sv, "depths"sv, "shrine"sv,
			"nest"sv, "hideout"sv, "grove"sv, "pass"sv, "chasm"sv };
		constexpr std::array kBuildingWords{ "house"sv, "home"sv, "inn"sv, "store"sv, "shop"sv, "hall"sv, "castle"sv, "palace"sv, "temple"sv,
			"tavern"sv, "barracks"sv, "jail"sv, "prison"sv, "hut"sv, "shack"sv, "lodge"sv, "cottage"sv, "manor"sv, "mill"sv, "farm"sv,
			"smithy"sv, "forge"sv, "bakery"sv, "stable"sv, "warehouse"sv, "guild"sv, "college"sv, "longhouse"sv, "chapel"sv, "mansion"sv,
			"estate"sv, "residence"sv, "quarters"sv, "cabin"sv, "library"sv, "museum"sv, "meadery"sv, "brewery"sv, "apothecary"sv };

		template <std::size_t N>
		bool AnyType(const RE::BGSLocation* a_loc, const std::array<std::string_view, N>& a_types)
		{
			for (auto t : a_types)
				if (a_loc->HasKeywordString(t))
					return true;
			return false;
		}

		template <std::size_t N>
		bool AnyType(const std::vector<const RE::BGSLocation*>& a_chain, const std::array<std::string_view, N>& a_types)
		{
			for (auto* l : a_chain)
				if (AnyType(l, a_types))
					return true;
			return false;
		}

		template <std::size_t N>
		bool AnyWord(const std::string& a_lower, const std::array<std::string_view, N>& a_words)
		{
			for (auto w : a_words)
				if (a_lower.find(w) != std::string::npos)
					return true;
			return false;
		}

		enum class Kind
		{
			kKeep,
			kBuilding
		};

		Kind Classify(RE::TESObjectCELL* a_cell)
		{
			std::string name = a_cell->GetFullName() ? a_cell->GetFullName() : "";
			std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (AnyWord(name, kAlwaysFogWords))
				return Kind::kKeep;

			std::vector<const RE::BGSLocation*> chain;  // the cell's location, then its parents (at most 4)
			for (auto* loc = a_cell->GetLocation(); loc && chain.size() < 4; loc = loc->parentLoc)
				chain.push_back(loc);

			if (!chain.empty()) {
				if (AnyType(chain.front(), kCaveTypes))
					return Kind::kKeep;
				if (AnyType(chain.front(), kBuildingTypes))
					return Kind::kBuilding;
				if (AnyType(chain, kCaveTypes))
					return Kind::kKeep;
			}
			const bool caveWord = AnyWord(name, kCaveWords), buildingWord = AnyWord(name, kBuildingWords);
			if (caveWord && !buildingWord)
				return Kind::kKeep;
			if (buildingWord && !caveWord)
				return Kind::kBuilding;
			if (!chain.empty() && AnyType(chain, kTownTypes))
				return Kind::kBuilding;
			return Kind::kKeep;
		}
	}

	void Apply()
	{
		auto* data = RE::TESDataHandler::GetSingleton();
		if (!data) {
			logger::warn("Interior fog: no data handler, nothing changed");
			return;
		}
		using Inherit = RE::INTERIOR_DATA::Inherit;
		std::uint32_t buildings = 0, kept = 0, noLighting = 0;
		for (auto* cell : data->interiorCells) {
			if (!cell || !cell->IsInteriorCell())
				continue;
			auto* light = cell->GetLighting();
			if (!light) {
				++noLighting;
				continue;
			}
			if (Classify(cell) != Kind::kBuilding) {
				++kept;
				continue;
			}
			light->fogNear = 100000.0f;
			light->fogFar = 150000.0f;
			light->fogClamp = 0.0f;
			light->lightingTemplateInheritanceFlags.reset(Inherit::kFogNear, Inherit::kFogFar, Inherit::kFogMax);
			++buildings;
		}
		logger::info("Interior fog: off in {} building interiors; {} interiors keep theirs (caves, dungeons, mines, ruins, sewers, unknown); {} without lighting data",
			buildings, kept, noLighting);
	}
}
