// SPDX-License-Identifier: GPL-3.0-or-later
// Reuse the same RE stubs and the real desktop window reader.
#define WINDOWS_NG_FIXTURE_ONLY
#include "WindowBank.cpp"

int main(int argc,char** argv) {
    using namespace LiveViews;
    const bool aliases=argc==2 && std::string_view(argv[1])=="aliases";
    const auto layers=WindowTables::load(Paths::PluginDirectory()/L"LivingWindowsNG");
    CHECK(layers.archBase(0x83171)==0x83171);
    CHECK(layers.archBase(0x02009B7F)==0x02009B7F);
    if(aliases) {
        CHECK(layers.arches.size()==8);
        CHECK(layers.archBase(0x4405709A)==0x83171);
        CHECK(layers.archBase(0x4405709B)==0x8316B);
        CHECK(layers.archBase(0x440F9E13)==0x10967E);
        CHECK(layers.archBase(0x4415B084)==0x775AF);
        CHECK(layers.archBase(0x441375E5)==0x77606);
        CHECK(layers.archBase(0x79005E06)==0x3EE46);
        CHECK(layers.archBase(0xFE45AABC)==0x105567);
        CHECK(layers.archBase(0x8705709A)==0x02009B7F);
        CHECK(layers.archBase(0x4405709C)==0x4405709C);
        for(const ID base:{0x4405709Au,0x4405709Bu,0x440F9E13u,0x4415B084u,0x441375E5u}) {
            Pane pane;
            pane.style=Pane::Style::Clear;
            pane.base=base;
            pane.width=86.4f;
            pane.height=62.56f;
            pane.fitArch(layers);
            CHECK(pane.arch.college && pane.glassWidth()==114.f && pane.glassHeight()==69.2f);
            CHECK(pane.base==base);
        }
    } else CHECK(layers.arches.empty());

    Bank bank;
    unsigned college=0,breeze=0;
    std::array<unsigned,2> lancets{},severio{};
    for(const auto* rooms:{&bank.rooms,&bank.street})
        for(const auto& [cell,walls]:*rooms) for(const auto& wall:walls)
            for(const auto& p:wall.panes) {
                const bool street=p.inside!=nullptr;
                const auto& room=street?*p.inside:p;
                float params[8];
                p.arch.constants(params);
                if(room.base==0x3EE55 || room.base==0x6181B) {
                    ++lancets[street];
                    if(cell==0x36ED5) ++severio[street];
                    // The vanilla windows have pointed ends below the surveyed
                    // centre. The live quad must cover both tips and shoulders.
                    CHECK(p.arch.lancet && !p.arch.college && params[7]==-2.f);
                    CHECK(p.arch.lift>0.f && p.height==(street?53.375f:61.25f));
                    const float depth=street?44.47f:52.47f;
                    CHECK(p.center.z-p.corners()[0].z>=depth);
                    CHECK(p.corners()[2].z-p.center.z>=depth);
                    CHECK(p.glassWidth()>=(street?22.07f:24.75f));
                    CHECK(p.glassWidth()<(street?22.25f:25.f));
                } else if(p.ref==0x3ED5B) {
                    CHECK((p.arch.lift>0.f)==aliases && !p.arch.lancet);
                    ++breeze;
                    CHECK(room.base==0x79005E06 && !p.arch.college && params[7]==0.f);
                    if(aliases && !street) {
                        CHECK(std::abs(p.corners()[0].z-127.1384f)<.002f);
                        CHECK(std::abs(p.corners()[2].z-254.8183f)<.002f);
                        CHECK(p.height==108.f && std::abs(p.center.z-186.81826f)<.001f);
                    }
                    if(aliases && street) CHECK(std::abs(p.arch.lift-10.7f)<.01f);
                } else {
                    CHECK((p.arch.lift>0.f)==aliases && !p.arch.lancet);
                    ++college;
                    CHECK(room.base==(p.ref==0x83185 ? 0x4405709A : 0x4405709B));
                    CHECK(!street || p.base==0xFE45AABC);
                    CHECK(p.arch.college==aliases && (params[7]<0.f)==aliases);
                    if(aliases) {
                        CHECK(p.glassWidth()==(street?112.f:114.f));
                        CHECK(p.glassHeight()==(street?69.4f:69.2f));
                    }
                }
                RE::TESBoundObject base{p.base,"modded-wall.nif"};
                RE::TESObjectREFR parent{street?p.world:p.cell};
                RE::TESObjectREFR ref{street?p.shell:p.ref,&base,&parent};
                ref.world=street?&parent:nullptr;
                ref.pos=p.referencePosition;
                ref.angle=p.referenceRotation;
                ref.scale=p.referenceScale;
                RE::TESObjectREFR::fixture=&ref;
                CHECK(originalPlaced(p));
                ref.pos.x+=1.f;
                CHECK(!originalPlaced(p));
                RE::TESObjectREFR::fixture=nullptr;
                Pane resized=p;
                resized.width+=1.f;
                resized.fitArch(layers);
                CHECK(resized.arch.lift==0.f);
            }
    CHECK(college==3 && breeze==2);
    CHECK(lancets[0]==30 && lancets[1]==30 && severio[0]==4 && severio[1]==4);
    return 0;
}
