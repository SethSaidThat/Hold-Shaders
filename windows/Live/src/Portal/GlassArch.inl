// SPDX-License-Identifier: GPL-3.0-or-later
// Included in LiveViews. Heights are measured from the original pane centre.
// A half outline runs from the peak to the jamb. The two intermediate
// positions are fractions of the half width, so mirrored bays share a fit.
struct GlassArch {
    float lift{}, first{}, second{};
    float slope{}, turn1{}, turn2{};
    // A positive gap leaves the base-game divider and painted tracery
    // between the clear glass and the small lights under a rosette.
    float gap{};
    // Some surveyed rectangles fit only the narrow chord near the top.
    // Keep the original dimensions for pairing with the opposite wall.
    float span{}, fullHeight{};
    bool college{},lancet{},mirrorFoot{},paintedTrio{};

    static GlassArch fit(float height, float peak, float u, float a, float v, float b, float edge) {
        const float s0=(a-peak)/u, s1=(b-a)/(v-u), s2=(edge-b)/(1.f-v);
        return {peak-.5f*height,u,v,s0,s1-s0,s2-s1};
    }
    static GlassArch framed(float width,float height,float peak,float u,float a,float v,float b,float edge) {
        auto arch=fit(height,peak,u,a,v,b,edge);
        arch.span=width;
        arch.fullHeight=height;
        return arch;
    }
    static GlassArch collegeLight(GlassArch arch) {
        arch.college=true;
        return arch;
    }
    static GlassArch volkihar(float scale) {
        // The tower meshes and CasLgWinFree01 share two opposing tips.
        // Keep the original centre. Both ends fit inside the full quad.
        const float peak=46.10f*scale;
        auto arch=framed(21.6f*scale,2.f*peak,peak,
            4.552f/10.8f,42.16f*scale,7.818f/10.8f,37.59f*scale,30.45f*scale);
        arch.mirrorFoot=true;
        return arch;
    }
    static GlassArch pointedPair(bool street) {
        // The surveyed rectangle spans only the shaft. Both ends flare
        // past the jambs and come to a point. Keep the original centre
        // and extend the quad to the bottom tip before fitting the crown.
        auto arch=street
            ? framed(22.12f,89.12f,44.625f,2.48f/11.06f,42.85f,9.34f/11.06f,34.02f,29.95f)
            : framed(24.82f,105.17f,52.62f,6.96f/12.41f,45.81f,10.79f/12.41f,40.18f,34.75f);
        arch.lancet=true;
        return arch;
    }
    static GlassArch tracery(float height,float span=0.f) {
        // Four lights span the broad pane. On gridded models each
        // top-row pane contains just one of them.
        const float dz=span>0.f ? 22.2f : 0.f;
        auto tip=fit(height,17.95f+dz,.355f,15.9f+dz,.6f,13.35f+dz,4.5f+dz);
        tip.gap=9.9f+dz-.5f*height;
        tip.span=span;
        tip.fullHeight=height;
        return tip;
    }
    void constants(float* out) const {
        out[0]=lift; out[1]=slope; out[2]=turn1; out[3]=turn2;
        // ArchStops.w reserves positive values for separated tracery.
        out[4]=0.f; out[5]=first; out[6]=second;
        out[7]=paintedTrio ? -4.f : mirrorFoot ? -3.f : lancet ? -2.f : college ? -1.f : gap;
    }
};

// Use the reference model and the surveyed opening together. A different
// model or a resized patch keeps its own bounds. Match each light in a
// split transom separately, on the street side only.
inline GlassArch archFor(ID model,ID room,ID ref,float w,float h,bool street,bool diamond,bool split) {
    const auto size=[&](float width,float height,float tolerance=.15f) {
        return std::abs(w-width)<tolerance && std::abs(h-height)<.08f;
    };
    const auto is=[&](ID id) {return model==WindowForms::runtime(id);};
    const auto fit=GlassArch::fit;
    const auto framed=GlassArch::framed;
    // The indoor and outdoor shells can have different curves and scales.
    const auto oneOf=[](ID id,std::initializer_list<ID> list) {
        return std::ranges::find(list,id)!=list.end();
    };
    // Bards College. Keep the recessed glass behind the mullion and
    // leave the smaller leaded rosette above each pair intact.
    if (street && !diamond && !split && room==0x6D7CF && model==0x37F0C && size(48.4f,107.58f))
        return framed(48.2f,106.90f,53.63f,.45643f,48.95f,.91286f,29.63f,10.50f);
    if (!diamond && !split && (room==0x6ABE0 || (street && (room==0x6ABB2 || room==0x6AD33)))) {
        if (!street && model==room && size(74.5f,178.f))
            return framed(74.26f,177.9f,89.2f,.478f,81.1f,.854f,67.2f,29.4f);
        // The larger upper arches have two stone dividers in front
        // of the glass. Stop below the painted roundel at the crown.
        if (street && model==0x37F0C && size(92.f,220.f))
            return framed(91.94f,219.8f,110.24f,.415f,102.4f,.853f,83.9f,48.1f);
        if (street && model==0x37F0C && size(88.f,151.51f))
            return framed(87.9f,151.12f,75.68f,.38f,68.3f,.876f,43.36f,22.7f);
    }
    // Proudspire has square room lights behind taller, painted dormers.
    if (street && !diamond && !split && model==0x37F0F && room==0x5D75E &&
        size(70.4f,111.19f))
        return framed(58.2f,94.8f,48.7f,.36f,45.07f,.79f,41.1f,35.4f);
    // The Imperial fort slits share a short vertical waist and two flat tips.
    // The glass narrows from a 25.568-unit span to 9.163 units at either end.
    if (diamond && !split && room==0x9C8CE && size(25.568f,108.884f) &&
        (street ? oneOf(model,{0x6F75E,0x3F1F9,0x2BC0F,WindowForms::runtime(0x0402AD44)}) : model==room)) {
        auto arch=framed(25.52f,108.84f,54.42f,
                         4.56f/12.76f,54.42f,8.66f/12.76f,28.46f,2.50f);
        arch.mirrorFoot=true;
        return arch;
    }
    // Whiterun inset windows. These surveys span the full pane, including
    // the pointed ends. Keep unrelated replacement walls on their own fit.
    if (diamond && !split && (street || model==room)) {
        const bool pair=(room==0x5D1D0 && oneOf(ref,{0x5D1BC,0x5D1C3}) && (!street || is(0x1CD25))) ||
                        (room==0x6181B && oneOf(ref,{0x617D2,0x617DB}) && (!street || is(0x22E46)));
        if (pair && (street ? size(22.07f,88.94f) : size(24.55f,104.94f)))
            return GlassArch::pointedPair(street);
        const bool guard=room==0x6B978 && ref==0x6B979;
        const bool gray=(room==0x3EE48 && oneOf(ref,{0x56E24,0x56E30})) ||
                        (room==0x3EE4D && oneOf(ref,{0x56E25,0x56E2C}));
        if (!street && (guard || gray) && size(58.46f,127.36f))
            return framed(58.1f,126.96f,63.58f,.339f,60.76f,.819f,52.80f,46.04f);
        if (street && guard && is(0x6B092) && size(41.28f,91.24f))
            return framed(41.05f,90.96f,45.58f,.339f,43.34f,.819f,37.92f,32.92f);
        if (street && gray && is(0x3DE2E) && size(43.07f,92.64f))
            return framed(42.65f,92.22f,46.22f,.370f,43.79f,.786f,38.35f,32.93f);
        if (room==0x5D1D1 && (street ? size(96.98f,50.12f) : size(136.f,53.f)) &&
            ((oneOf(ref,{0x5D20D,0x5D217}) && (!street || is(0x1BF78))) ||
             (ref==0x5D63F && (!street || is(0x2CC5F))) ||
             (oneOf(ref,{0x7CDA7,0x7D68F}) && (!street || is(0x7CD56))) ||
             (oneOf(ref,{0x56FAD,0x56FB2,0x56FB9,0x56FBB}) && (!street || is(0x3CDEE))))) {
            GlassArch arch{};
            arch.paintedTrio=true;
            return arch;
        }
    }
    // The timber arches in Windhelm are the same size indoors. Their
    // street-facing counterparts vary with the width of the dormer.
    if (!diamond && !split) {
        if (!street && model==room && size(26.30f,45.60f,.05f) &&
            oneOf(room,{0x79036,0x7903A,0x79040,0x7904D,0x7BB5F}) &&
            oneOf(ref,{0x7904E,0x7904F,0x79057,0x79059,0x7905B,0x79069,
                0x7BB17,0x7BB18,0x7BB19,0x7BB25,0x7BB1C,0x7BB2D,0x7BB3A,0x7D135,0x7D137,
                0x7D139,0x7D1C0,0x7D304,0x7D305,0x7D306,0x7D307,0x815FE,
                0xDA26A,0xDA26B,0xDA271}))
            return framed(25.94f,45.2f,22.72f,.40f,21.21f,.91f,12.07f,5.28f);
        if (street && model==0xF3D0C && room==0x79040 &&
            oneOf(ref,{0x7D304,0x7D305,0x7D306,0x7D307})) {
            if (size(41.21f,70.97f,.06f))
                return framed(41.09f,70.30f,35.43f,.384f,33.36f,.710f,27.509f,8.83f);
            if (size(41.21f,70.73f,.06f))
                return framed(41.09f,70.30f,35.30f,.38f,33.20f,.71f,27.37f,8.24f);
            if (size(43.76f,70.70f,.06f))
                return framed(43.5f,70.30f,35.30f,.417f,33.20f,.724f,27.3f,8.24f);
        }
        if (street && oneOf(model,{0x812A1,0xA8A15,0xC0C2E,0xC0C2F}) &&
            oneOf(ref,{0x79069,0x7BB3A,0x815FE,0xDA26A,0xDA26B,0xDA271})) {
            if (size(19.34f,33.67f,.05f))
                return framed(19.21f,33.20f,16.654f,.422f,15.775f,.729f,12.985f,4.333f);
            if (size(18.21f,33.73f,.09f))
                return framed(18.05f,33.40f,16.78f,.386f,15.80f,.715f,13.01f,4.36f);
        }
        if (street && oneOf(model,{0x812A1,0xA8A15})) {
            if (oneOf(ref,{0x79059,0x7BB17,0x7BB18,0x7BB1C}) &&
                (size(26.30f,45.55f,.05f) || size(26.30f,45.69f,.05f)))
                return framed(25.94f,45.2f,22.72f,.40f,21.21f,.91f,12.07f,5.28f);
            if (oneOf(ref,{0x7904E,0x7904F,0x79057,0x7905B,0x7BB2D})) {
                if (size(23.99f,41.24f,.09f))
                    return framed(23.79f,40.82f,20.48f,.386f,19.28f,.712f,15.91f,5.05f);
                if (size(25.47f,41.16f,.05f))
                    return framed(25.25f,40.82f,20.48f,.422f,19.25f,.727f,15.84f,5.02f);
                if (size(22.26f,41.24f,.09f))
                    return framed(22.08f,40.82f,20.48f,.386f,19.28f,.712f,15.91f,5.05f);
                if (size(23.64f,41.16f,.05f))
                    return framed(23.44f,40.82f,20.48f,.422f,19.25f,.727f,15.84f,5.02f);
            }
        }
        if (street && room==0x7904D) {
            if (model==0x3839F && oneOf(ref,{0x7D135,0x7D137,0x7D139}) && size(28.71f,48.14f))
                return framed(28.48f,47.70f,23.93f,.421f,22.55f,.729f,18.72f,6.42f);
            if (model==0x3842C && ref==0x7D1C0) {
                if (size(25.30f,47.66f))
                    return framed(25.08f,47.23f,23.70f,.421f,22.35f,.729f,18.58f,6.39f);
                if (size(28.43f,47.66f))
                    return framed(28.20f,47.23f,23.70f,.421f,22.35f,.729f,18.58f,6.39f);
            }
        }
    }
    // Match the covered glass in these houses to each side of the wall.
    // Hjerim has three small openings inside and two larger ones outside.
    if (!diamond && !split) {
        if (!street && model==room && size(26.3f,45.6f,.05f) &&
            ((oneOf(ref,{0x81401,0x81405,0x81409,0x8140B}) && room==0x7904D) ||
             (room==0x79036 && oneOf(ref,{0x81402,0x81406,0x8140A,0x8140C})) ||
             (room==0x7903A && oneOf(ref,{0x81462,0x81466,0x8146A,0x8146C,0x81470,0x81474})) ||
             (oneOf(ref,{0x7EF48,0x813FD,0x813FE}) && room==0x79040) || (ref==0x8160F && room==0x79036)))
            return framed(25.94f,45.2f,22.72f,.40f,21.21f,.91f,12.07f,5.28f);
        if (street && model==0xF3D0A) {
            // Hjerim's three-light dormers have a wider center light.
            if (room==0x79036 && oneOf(ref,{0x81402,0x81406,0x8140A,0x8140C})) {
                if (size(41.21f,70.97f))
                    return framed(41.09f,70.30f,35.43f,.384f,33.36f,.710f,27.509f,8.83f);
                if (size(41.21f,70.73f))
                    return framed(41.09f,70.30f,35.30f,.38f,33.20f,.71f,27.37f,8.24f);
                if (size(43.76f,70.70f))
                    return framed(43.5f,70.30f,35.30f,.417f,33.20f,.724f,27.3f,8.24f);
            }
            if ((ref==0x81405 || ref==0x81401) && room==0x7904D && size(41.21f,70.97f))
                return framed(41.09f,70.30f,35.43f,.384f,33.36f,.710f,27.509f,8.83f);
            if ((ref==0x81405 || ref==0x81401) && room==0x7904D && size(40.20f,70.70f))
                return framed(40.07f,70.54f,34.664f,.368f,33.18f,.702f,27.33f,8.651f);
            if ((ref==0x813CD || ref==0x813CE) && room==0x7BAB9 && size(53.4f,68.58f))
                return framed(53.27f,68.5f,34.23f,.517f,30.84f,.792f,24.51f,16.06f);
        }
        if (street && ((model==0xC0C2E && ref==0x7EF48 && room==0x79040) ||
            (model==0xF3D0A && room==0x7903A && oneOf(ref,{0x81462,0x81466,0x8146A,0x8146C,0x81470,0x81474})))) {
            // The shader uses positive rise to enable the arch mask.
            // Keep the rectangular section below the measured peak.
            if (size(19.34f,33.67f)) {
                if (model==0xF3D0A)
                    return framed(19.21f,33.20f,16.654f,.422f,15.775f,.729f,12.985f,4.333f);
                return framed(19.21f,33.55f,16.654f,.422f,15.775f,.729f,12.985f,4.333f);
            }
            if (size(18.21f,33.73f))
                return framed(18.05f,33.40f,16.78f,.386f,15.80f,.715f,13.01f,4.36f);
        }
        if (street && model==0xC0C2F && ref==0x815C0 && room==0x7BAB9 && size(53.54f,46.91f))
            return framed(53.39f,46.84f,23.4f,.517f,20.13f,.792f,13.95f,5.766f);
    }
    // White Phial roof lights. Their glass is recessed into the arch.
    if (!diamond && !split && (ref==0x7D283 || ref==0x7D1BE) &&
        (room==0x79040 || room==0x7904D)) {
        if (!street && model==room && size(26.3f,45.6f,.05f))
            return framed(25.94f,45.2f,22.72f,.40f,21.21f,.91f,12.07f,5.28f);
        if (street && model==0x3842C && size(25.09f,43.8f,.05f))
            return framed(24.80f,43.44f,21.86f,.40f,20.42f,.91f,11.68f,5.13f);
    }
    if (!diamond && !split && room && model && room==WindowForms::runtime(0x02009B7F)) {
        if (!street && model==room) {
            if (size(15.f,59.f)) return GlassArch::volkihar(1.f);
            if (size(12.9f,50.74f)) return GlassArch::volkihar(.86f);
        }
        if (street && size(15.f,59.f) &&
            (is(0x0200098F) || is(0x0200DD58) || is(0x0200DD59) || is(0x0200DD5C)))
            return GlassArch::volkihar(1.f);
    }
    if (!street) {
        // Windhelm
        if (!diamond && (size(20.51f,35.08f) || size(20.51f,35.2f)) && oneOf(room,{0x79036,0x7903A,0x79040,0x7904D,0x7BB5F,0xECCE1}))
            return framed(24.7f,38.f,26.f,.408f,24.70f,.753f,20.92f,13.90f);
        if (!diamond && size(76.7f,58.25f) && room==0x7BAB9)
            return framed(99.5f,66.7f,55.86f,.50f,50.15f,.812f,37.81f,23.96f);
        if (!diamond && size(15.84f,28.8f) && room==0x54AB3)
            return framed(19.7f,31.3f,21.40f,.513f,20.18f,.875f,16.34f,12.92f);
        // College of Winterhold
        if (!diamond && size(86.4f,62.56f) && oneOf(room,{0x775A3,0x775AF,0x77606,0x7767A,0x7767B,0x77EE9,0x7C94D,0x8316B,0x83171,0x10967E}))
            return GlassArch::collegeLight(framed(114.f,69.2f,56.9f,.5263f,48.88f,.9116f,26.9f,14.75f));
        if (!diamond && size(112.f,594.f) && room==0x7C94D)
            return GlassArch::collegeLight(fit(h,301.8f,0.45f,295.74f,0.838f,278.12f,261.72f));
        // The lower edge of these windows extends below the measured
        // top chord. Keep the original rosette rise and divider gap.
        if (!diamond && size(58.f,64.4f) && oneOf(room,{0x6E8F7,0x7F368,0x7DDB2})) {
            auto arch=GlassArch::tracery(58.2f,58.f);
            arch.fullHeight=h;
            return arch;
        }
        // Solitude. These three meshes have four lights under the rosette.
        if (!diamond && ((room==0x6E8F7 && size(32.25f,53.18f)) ||
                         (room==0x7F368 && size(33.12f,53.89f)) ||
                         (room==0x7DDB2 && size(32.65f,53.84f))))
            return GlassArch::tracery(58.2f,58.f);
        if (!diamond && size(35.52f,65.96f) && oneOf(room,{0x57033,0x57227}))
            return framed(42.2f,80.3f,54.12f,.308f,53.12f,.616f,52.12f,43.25f);
        if (!diamond && size(35.52f,66.18f) && oneOf(room,{0x73C4E,0x73C50,0x73C53,0x75BC8,0x75C40}))
            return framed(42.2f,80.3f,54.3f,.303f,52.96f,.607f,51.62f,43.15f);
        if (!diamond && size(39.27f,73.92f) && oneOf(room,{0x5B38A,0x5B395}))
            return framed(48.4f,90.1f,60.7f,.145f,60.7f,.75f,53.45f,46.f);
        if (!diamond && size(39.22f,73.44f) && room==0x5B382)
            return framed(48.4f,90.1f,60.28f,.13f,60.05f,.75f,53.18f,46.05f);
        // Thirsk. The survey rectangle ends above the sloped sill.
        // Fit the opening where the glass meets the timber on each model.
        if (diamond && size(50.66f,146.f) && room==WindowForms::runtime(0x4026C7B))
            return framed(54.98f,169.1f,95.f,.25f,95.f,.69f,83.85f,76.f);
        if (diamond && size(49.f,146.f) && room==WindowForms::runtime(0x4026C7B))
            return framed(53.9f,169.1f,95.f,.259f,95.f,.68f,84.2f,76.f);
        if (!diamond) return {};
    } else {
        // Windhelm
        if (!diamond && !split && size(14.204f,25.977f) &&
            oneOf(model,{0x812A1,0xA8A15,0xC0C2E,0xC0C2F,0xF3D0A}) && oneOf(room,{0x79036,0x7903A,0x79040}))
            return fit(h,19.44f,0.491f,18.46f,0.907f,15.66f,14.26f);
        if (!diamond && !split && size(17.365f,31.758f) &&
            model==0xA8A15 && room==0x79040)
            return fit(h,23.76f,0.491f,22.56f,0.907f,19.15f,17.43f);
        if (!diamond && !split && size(18.711f,31.758f) &&
            model==0x812A1 && oneOf(room,{0x79036,0x7904D}))
            return fit(h,23.76f,0.491f,22.56f,0.907f,19.15f,17.43f);
        if (!diamond && !split && size(19.57f,33.787f) &&
            model==0xC0C2D && room==0x79040)
            return fit(h,25.29f,0.491f,24.01f,0.907f,20.38f,18.56f);
        if (!diamond && !split && size(20.511f,35.12f) &&
            oneOf(model,{0x812A1,0xA8A15,0xC0C2D}) && oneOf(room,{0x7903A,0x79040,0x7BB5F}))
            return fit(h,26.29f,0.491f,24.96f,0.907f,21.18f,19.29f);
        if (!diamond && !split && size(32.142f,54.463f) &&
            oneOf(model,{0xF3D0A,0xF3D0C}) && oneOf(room,{0x79036,0x79040}))
            return fit(h,40.68f,0.491f,38.62f,0.907f,32.75f,29.81f);
        if (!diamond && !split && size(32.142f,54.644f) &&
            oneOf(model,{0xF3D0A,0xF3D0C}) && oneOf(room,{0x79036,0x79040}))
            return fit(h,40.81f,0.491f,38.75f,0.907f,32.89f,29.94f);
        if (!diamond && !split && size(15.083f,25.924f) &&
            oneOf(model,{0x812A1,0xA8A15,0xC0C2E,0xC0C2F,0xF3D0A}) && oneOf(room,{0x79036,0x7903A,0x79040}))
            return fit(h,19.52f,0.537f,18.38f,0.928f,15.6f,14.45f);
        if (!diamond && !split && size(18.439f,31.692f) &&
            model==0xA8A15 && room==0x79040)
            return fit(h,23.87f,0.537f,22.47f,0.928f,19.07f,17.67f);
        if (!diamond && !split && size(19.869f,31.692f) &&
            model==0x812A1 && oneOf(room,{0x79036,0x7904D}))
            return fit(h,23.87f,0.537f,22.47f,0.928f,19.07f,17.67f);
        if (!diamond && !split && size(19.735f,36.702f) &&
            oneOf(model,{0x3842C,0xA8A15}) && oneOf(room,{0x79036,0x7904D}))
            return fit(h,27.43f,0.537f,26.08f,0.928f,22.28f,20.71f);
        if (!diamond && !split && size(22.176f,36.702f) &&
            oneOf(model,{0x3842C,0xA8A15}) && oneOf(room,{0x79036,0x7904D}))
            return fit(h,27.43f,0.537f,26.08f,0.928f,22.28f,20.71f);
        if (!diamond && !split && size(22.398f,37.069f) &&
            model==0x3839F && room==0x7904D)
            return fit(h,27.71f,0.537f,26.34f,0.928f,22.5f,20.92f);
        if (!diamond && !split && size(34.131f,54.442f) &&
            oneOf(model,{0xF3D0A,0xF3D0C}) && oneOf(room,{0x79036,0x79040}))
            return fit(h,40.39f,0.537f,38.55f,0.928f,32.7f,30.29f);
        if (!diamond && !split && size(76.696f,58.248f) &&
            oneOf(model,{0x3842C,0xA8A15,0xE2BCC}) && room==0x7BAB9)
            return fit(h,56.01f,0.239f,56.01f,0.687f,49.76f,39.69f);
        if (!diamond && !split && size(77.463f,58.831f) &&
            model==0x3839F && room==0x7BAB9)
            return fit(h,56.57f,0.239f,56.57f,0.687f,50.26f,40.09f);
        if (!diamond && !split && size(77.463f,69.598f) &&
            model==0x3839F && room==0x7BAB9)
            return fit(h,66.93f,0.239f,66.93f,0.687f,60.62f,50.44f);
        if (!diamond && !split && size(40.151f,30.494f) &&
            model==0xC0C2F && room==0x7BAB9)
            return fit(h,29.33f,0.239f,29.33f,0.687f,26.06f,20.78f);
        // Candlehearth
        if (!diamond && !split && size(15.884f,28.799f) &&
            model==0x37E42 && room==0x54AB3)
            return framed(19.5f,30.7f,21.5f,.519f,20.29f,.796f,18.01f,13.70f);
        // Solitude. These three sizes share the same painted frame.
        // Stop inside the lead border and extend the glass down to the sill.
        const auto manor=[](float scale) {
            return GlassArch::framed(33.4f*scale,63.2f*scale,40.65f*scale,
                                     .54f,38.56f*scale,.686f,37.13f*scale,31.10f*scale);
        };
        // The square interior sash faces a round-topped Embassy window.
        if (!diamond && !split && size(28.416f,52.944f) &&
            model==0x7BC44 && ref==0x7F346 && room==0x5D75D)
            return manor(1.f);
        if (!diamond && !split && size(31.872f,59.384f) &&
            model==0x37F07 && oneOf(room,{0x63E2F,0x63E40}))
            return manor(1.12163f);
        if (!diamond && !split && size(30.689f,57.18f) &&
            model==0x7BC8A && room==0x5B38A)
            return manor(1.08f);
        // The Winking Skeever uses square indoor sashes behind arched
        // street openings, including the stair landing.
        if (!diamond && !split && size(28.416f,52.944f) &&
            model==0x37F0B && (room==0x570AF || room==0x6079A))
            return manor(1.f);
        if (!diamond && !split && size(28.416f,52.944f) &&
            model==0x37F08 && room==0x57033)
            return manor(1.f);
        if (!diamond && !split && size(28.416f,52.944f) &&
            oneOf(model,{0x24F1E,0x37F07,0x37F08,0x37F09,0x37F0B,0x37F0F,0x7BC44,0x7BC8A,0x7F303,0x8618F}) && oneOf(room,{0x57227,0x5B382,0x5B38A,0x5B395,0x609CC,0x63E2F,0x63E40,0x7F368}))
            return manor(1.f);
        if (!diamond && !split && size(28.12f,51.68f) &&
            model==0x37F0D && room==0x5B38A)
            return fit(h,42.57f,0.36f,42.57f,0.711f,42.57f,38.51f);
        if (!diamond && !split && size(28.12f,52.36f) &&
            model==0x37F0E && room==0x5B38A)
            return fit(h,43.13f,0.36f,42.11f,0.711f,41.13f,37.07f);
        // Bryling and Erikur have different crowns above the same recess.
        if (!diamond && !split && size(28.12f,53.04f)) {
            if (model==0x37F0E && room==0x5D757 && ref==0xD9888)
                return framed(33.f,62.8f,41.15f,.33f,39.52f,.55f,38.44f,31.01f);
            if (model==0x37F0D && room==0x5B38A && ref==0x5F019)
                return framed(33.f,62.8f,41.15f,.33f,40.06f,.55f,39.33f,31.90f);
        }
        if (!diamond && !split && size(28.12f,53.04f) && ref!=0xD9CA1 &&
            oneOf(model,{0x37F0D,0x37F0E}) && oneOf(room,{0x5B382,0x5B38A,0x5B395,0x5D757,0x5D797}))
            return fit(h,43.69f,0.36f,42.67f,0.711f,41.69f,37.63f);
        if (!diamond && !split && size(28.12f,53.04f) && ref==0xD9CA1 &&
            model==0x37F0E && room==0x5D757)
            return fit(h,43.69f,0.36f,42.17f,0.711f,40.69f,36.63f);
        if (!diamond && !split && size(28.86f,52.36f) &&
            model==0x37F0D && room==0x5B38A)
            return fit(h,43.23f,0.36f,42.19f,0.728f,41.12f,37.2f);
        if (!diamond && !split && size(28.86f,53.04f) &&
            model==0x37F0E && oneOf(room,{0x5B382,0x5B38A,0x5D757}))
            return fit(h,43.79f,0.36f,42.75f,0.728f,41.68f,37.76f);
        // Thalmor
        if (!diamond && !split && size(30.305f,52.431f) &&
            model==0x7BC8A && room==0x7DDB2)
            return GlassArch::tracery(57.5f,55.5f);
        // College
        if (!diamond && !split && size(86.4f,62.56f) &&
            oneOf(model,{0x105567,0x105569}) && oneOf(room,{0x775A3,0x775AF,0x77606,0x7767A,0x7767B,0x77EE9,0x8316B,0x83171}))
            return GlassArch::collegeLight(framed(112.f,69.4f,57.05f,.4209f,53.94f,.8725f,34.54f,17.30f));
        if (!diamond && !split && size(112.002f,562.f) &&
            model==0x105569 && room==0x7C94D)
            return GlassArch::collegeLight(fit(h,286.01f,0.2773f,283.96f,0.6695f,274.86f,250.74f));
        // Thirsk
        if (diamond && !split && size(36.821f,108.f,0.025f) &&
            model==WindowForms::runtime(0x4026AC5) && room==WindowForms::runtime(0x4026C7B))
            return framed(40.54f,125.4f,71.17f,.241f,71.17f,.68f,62.8f,56.66f);
        if (diamond && !split && size(36.749f,108.f,0.025f) &&
            model==WindowForms::runtime(0x4026AC5) && room==WindowForms::runtime(0x4026C7B))
            return framed(40.64f,125.f,70.48f,.24f,70.48f,.68f,62.12f,56.09f);
        // Whiterun
        if (diamond && !split && size(29.364f,147.412f) &&
            oneOf(model,{0x1BF78,0x2CC5F,0x3CDEE,0x3DE2E,0x4CC28,0x7CD56}) && oneOf(room,{0x5D613,0x5D614,0x5D616,0x6B05B}))
            return fit(h,74.26f,0.033f,74.26f,0.553f,71.96f,68.78f);
        if (diamond && split && size(21.758f,28.2f) &&
            oneOf(model,{0x1BF78,0x22E46,0x4CC28}) && oneOf(room,{0x5D610,0x6175E,0x61761,0x61762}))
            return fit(h,15.f,0.054f,15.f,0.55f,9.04f,3.61f);
        if (diamond && split && size(21.389f,28.2f) &&
            oneOf(model,{0x1BF78,0x22E46,0x4CC28}) && oneOf(room,{0x5D610,0x6175E,0x61761,0x61762}))
            return fit(h,15.f,0.071f,15.f,0.55f,9.14f,3.63f);
        if (diamond && split && size(25.288f,28.2f) &&
            model==0x4CC28 && oneOf(room,{0x6175E,0x61761}))
            return fit(h,15.f,0.054f,15.f,0.55f,8.99f,3.53f);
        if (diamond && split && size(24.862f,28.2f) &&
            model==0x4CC28 && oneOf(room,{0x6175E,0x61761}))
            return fit(h,15.f,0.071f,15.f,0.55f,9.1f,3.55f);
        if (split || !diamond) return {};
    }
    if (size(18.f,76.f) && WindowForms::files().owns(3,room)) {
        // Hearthfire has five separate street models as well as shared walls.
        ID expected=room;
        switch(room&0xFFFFFFu) {
        case 0x314A: case 0x314B: case 0x314E: case 0x314F:
        case 0x3151: case 0x3152: case 0x3155: case 0x3156: break;
        case 0x3200: expected=WindowForms::runtime(0x030031FF); break;
        case 0x31F6: expected=WindowForms::runtime(0x030031F4); break;
        case 0x3CBD: expected=WindowForms::runtime(0x03003CBC); break;
        case 0x3208: expected=WindowForms::runtime(0x03003206); break;
        case 0x3207: expected=WindowForms::runtime(0x03003205); break;
        default: return {};
        }
        if (model==(street ? expected : room))
            return fit(h,61.05f,.36f,57.4f,.72f,53.8f,48.65f);
    }
    switch(room) {
    case 0x3EE46: case 0x3EE48: case 0x3EE4D:
        // The measured glass is 127.36 high and the survey centre is four
        // units below its midpoint. Extend to the sill at -59.68 while
        // keeping the same centre, peak, and paired street coordinates.
        if (!street && size(54.46f,108.f))
            return framed(w,119.36f,68.f,.36f,65.25f,.875f,57.2f,53.1f);
        if (!street) break;
        if (is(0x040281F6) && size(35.26f,59.f))
            return fit(h,48.5f,.412f,46.36f,.966f,40.65f,39.8f);
        if (!size(38.27f,77.f)) break;
        if (is(0x28E17) && (ref==0x3EFCF || ref==0x3EFD0))
            return fit(h,51.5f,.38f,49.36f,.89f,43.65f,40.75f);
        if (is(0x28E17) || is(0x2AC8B) || is(0x506FA) || is(0x04029451) || is(0x040281F6))
            return fit(h,49.2f,.38f,47.05f,.89f,41.32f,38.45f);
        break;
    case 0x3EE55: case 0x6181B:
        if (!street && size(18.85f,61.25f))
            return GlassArch::pointedPair(false);
        if (street && size(16.69f,53.375f) &&
            (is(0x28E17) || is(0x2AC8B) || is(0x3CDE3) || is(0x04028643) || is(0x040281F6)))
            return GlassArch::pointedPair(true);
        break;
    case 0x73C40: case 0x73C1A: case 0x73C17:
    case 0x73B89: case 0x73B8A:
        if (!street && size(44.f,60.f))
            return fit(h,42.25f,.48f,40.25f,.845f,35.25f,30.35f);
        if (street && is(0x51925) && size(32.f,52.f))
            return fit(h,36.75f,.48f,35.1f,.875f,30.55f,27.2f);
        break;
    case 0x74A8D: case 0x74AAF: case 0x74AB0: case 0x75A9B: case 0x75AE9:
        if (!street && (size(50.f,163.f) || size(51.66f,163.f)))
            return fit(h,94.2f,.28f,94.2f,.875f,80.1f,77.1f);
        if (street && is(0x41246) && (size(36.51f,122.f) || size(37.81f,122.f)))
            return fit(h,70.35f,.265f,70.35f,.875f,59.48f,57.25f);
        break;
    }
    return {};
}
