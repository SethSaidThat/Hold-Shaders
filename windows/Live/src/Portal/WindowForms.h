// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <string_view>

namespace WindowForms {
// Prefixes belong to a table directory. Runtime FE IDs contain a 12-bit
// plugin index as well as a 12-bit local ID, even for light .esp files.
struct Index {
    struct Slot {
        RE::FormID prefix{};
        RE::FormID mask{};  // zero if the file is absent
    };
    std::array<Slot,0xFE> slots{};

    Index() {
        slots[0]={0,0xFFFFFFu};
        constexpr std::string_view names[]={
            "Skyrim.esm","Update.esm","Dawnguard.esm","HearthFires.esm","Dragonborn.esm"};
        if (auto* data=RE::TESDataHandler::GetSingleton()) {
            for(unsigned i=1;i<std::size(names);++i) {
                const auto slot=data->GetLoadedModIndex(names[i]);
                if(slot && *slot>0 && *slot<0xFE) slots[i]={RE::FormID(*slot)<<24,0xFFFFFFu};
            }
        }
    }

    bool bind(unsigned key,std::string_view name) {
        auto* data=RE::TESDataHandler::GetSingleton();
        if(!data || key<5 || key>=slots.size()) return false;
        Slot slot;
        if(const auto light=data->GetLoadedLightModIndex(name); light && *light<0x1000) {
            slot={0xFE000000u | (RE::FormID(*light)<<12),0xFFFu};
        } else if(const auto full=data->GetLoadedModIndex(name); full && *full>0 && *full<0xFE) {
            slot={RE::FormID(*full)<<24,0xFFFFFFu};
        } else return false;
        // Resolve once per file at data load. LookupFormID adds the local
        // value, so never pass it an untrusted value that could carry over.
        const auto id=data->LookupFormID(1,name);
        if(id!=(slot.prefix|1u)) return false;
        slots[key]={id-1u,slot.mask};
        return true;
    }

    RE::FormID resolve(RE::FormID id) const {
        const unsigned key=id>>24;
        const auto local=id&0xFFFFFFu;
        if(key>=slots.size() || !local || local>slots[key].mask) return 0;
        return slots[key].prefix|local;
    }
    bool owns(unsigned key,RE::FormID id) const {
        return key<slots.size() && slots[key].mask && (id & ~slots[key].mask)==slots[key].prefix;
    }
};
inline const Index& files() {
    static const Index loaded{};
    return loaded;
}
inline RE::FormID runtime(RE::FormID id) {
    return id>>24 ? files().resolve(id) : id;
}
}
