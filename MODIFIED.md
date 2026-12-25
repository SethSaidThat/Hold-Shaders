# Changes in Hold Shaders

Hold Shaders is a modified version of Bottled Shaders (https://github.com/InTheBottle/Bottled-Shaders), branch
`Bottle-Compendium` at commit `a2ebc86` (23 Nov 2026), which is a modified version of Community Shaders
(https://github.com/community-shaders/skyrim-community-shaders). This file is the notice required by section 5(a) of the
GNU General Public License v3: it says what was changed, by whom, and when.

## 23 Nov 2026, SethSaidThat (Modhold)

- The product name shown to players is "Hold Shaders" (menu title, Skyrim's own settings menu entry, messages,
  translations). Runtime identifiers are unchanged: the DLL name, the `CommunityShaders` folders and settings files, and
  the exported API (`BottledShaders_*` wetness functions included).
- The log file is `HoldShaders.log`.
- The Bottled Shaders bottle logo is no longer drawn; a Hold Shaders diamond mark (`Util::Icons::DrawHoldMark`) is drawn
  in its place.
- The credits for Bottled Shaders and Community Shaders are shown when hovering the menu title and are kept in the DLL
  (`Plugin::CREDITS`).
- The release archive is named `HoldShaders_AIO`.
- The upstream Nexus upload workflow and the Discord notification workflow are removed (and the Nexus dry-run job in release-build.yaml), so nothing posts to Nexus or an upstream Discord from this fork.
- Licences for the AMD FidelityFX runtime DLLs and the three icon fonts built into the DLL now ship in `SKSE/Plugins/CommunityShaders/Licenses` (THIRD_PARTY.md lists them).
- The credits line ends with the no-warranty notice and the source link.
- GitHub release and pull-request build names say Hold Shaders.
- README: the upstream badges (they link the upstream repository, issues and Discord) are removed so Hold Shaders users are not sent to the upstream teams; the licence link points at COPYING.txt.
- The menu works with a controller: D-pad or left stick moves, A selects, B backs out of a field, popup or page and then
  closes (it acts as Escape), LB / RB step to the previous / next feature page, the right stick scrolls, the triggers
  adjust values slower / faster, and pressing both sticks in opens and closes the menu (that combo is kept from the game).
  While the menu is open the controller no longer reaches the game. The status bar shows the controller buttons once the
  controller is used.
- The menu header has a Modhold button that asks first, then opens the Hold Shaders Modhold page or SethSaidThat's
  Modhold page in the browser.
- Added the "Hold Shaders" Baseline preset pack: its colour grading (Post Processing, Color Grading and Tone Mapping)
  is a little darker than stock, with softer highlights and slightly richer colour.
- Lighter first launch (23 Nov 2026, after a player's desktop froze at the main menu on the first launch): the startup
  shader compile uses half the logical CPU threads minus one (was all but two), background compiling a quarter of the
  performance cores (was half), and the one-time Unified Water cache build a quarter of the threads, at most 4, at
  below-normal priority (was all but four at normal priority). A player's own "Compiler Threads" settings still win.
- The Performance Overlay (FPS graph, draw calls, frame time) starts hidden on a fresh install (`ShowInOverlay` defaults
  to false); players open it with the overlay key (F10) or from the menu. A saved choice still wins.
- The first-time setup screen works with a controller: A, B or Start finishes it (the menu key stays End), as do both
  sticks pressed in, and the screen says so. While it shows, it no longer keeps the controller from the game; only
  the menu and the editors do (hold.3 kept the controller from the game on that screen too).
- 2.0.0-hold.7 (1 Dec 2026): merged Bottled Shaders' Bottle-Compendium up to a5d43670d (30 Nov 2026), which carries
  Community Shaders 2.0's changes up to then (surface rain flow, physical sky, skin, SSGI/SSR and the rest).
- The world map with MAPHOLD (Modhold Core's flat map): MAPHOLD.dll counts as a flat world map like FlatMapMarkersSSE.dll,
  so Effects11, Post Processing and Linear Lighting stay off on the map; Physical Sky's fallback haze is kept to a faint
  trace on the map (it fogged the whole map near-white); Snow Cover's blacklist skips the MAPHOLD map sheet and table.
- The Hold Shaders preset pack also sets: Screen Space GI adds its bounce light on top of the game's ambient light
  (UseDynamicCubemapsAsFallback off) with softer ambient occlusion (AOPower 0.6); softer character contact shadows
  (Capsule Shadows 0.35/0.35); more sky light under roofs (Skylighting MinDiffuseVisibility 0.4); Advanced Skin fuzz
  roughness 0.35 (look 0.1.4).
- 2.0.0-hold.8 (2 Dec 2026): Snow Cover never draws on the world or local map (package/Shaders/Lighting.hlsl: the Snow Cover
  test also requires that the map menu is closed). From the map camera every map surface sits above the snow line, so Snow
  Cover painted the map white; the node-name blacklist ("MAPHOLD sheet" / "MAPHOLD table") did not hold in every setup
  (a Skyrim 1.7.104 player's MAPHOLD map stayed white with only pale relief showing).
- 2.0.0-hold.9 (2 Dec 2026): the Hold Shaders preset pack (look 0.1.5) starts Physical Sky off (Baseline/PhysicalSky.json,
  "enabled": false). In storm weathers its atmosphere washed the whole world out to white outdoors; with it off the game's own
  sky and weather draw. A player who switched Physical Sky on and saved keeps it on.
- 2.0.0-hold.10 (2 Dec 2026): no fog inside buildings, fog kept in caves, dungeons, mines, ruins and sewers (new
  src/Hold/InteriorFog.cpp, called once at kDataLoaded from src/XSEPlugin.cpp). Every interior cell from every plugin is
  classified by its location type (then parent locations, then its name); a building's fog starts at 100000 units with its
  strength capped at 0 and stops coming from its lighting template. In memory only: no plugin or save changes. It replaces
  Modhold Core's Interior Fog Off patch plugins.
- 2.0.0-hold.11 (2 Dec 2026, Modder 2's review of hold.10, which was never published): the interior fog rule matches short
  words whole ("Inn" but not "Inner Sanctum"), uses the same word lists as Modhold Core's patch, logs its totals per rule,
  logs the fog values of the first three changed buildings the player enters (runtime proof), and can be switched off in
  SKSE/Plugins/CommunityShaders/HoldShaders.ini ([Interior Fog] bFogOffInBuildings, default 1).
- 2.0.0-hold.20 (19 Dec 2026): Post Processing no longer adds noise to the graded picture while it is still linear
  (features/Post Processing: ColorGrading/Apply.hlsli, ColorGrading/colorgrading.hlsl, Composite/composite.ps.hlsl, undoing the
  shader part of Bottled Shaders' 9202b81bd). package/Shaders/ISHDR.hlsl gamma-encodes that picture afterwards, which made the
  noise 4 to 5 times too strong in dark areas: a visible dot pattern. ISHDR adds its own noise after the encode, as before.
- The shader cache key also covers plugins that rewrite shader text through this DLL's compiler imports (src/ShaderDDC.cpp).
- 2.0.0-hold.21 (19 Dec 2026): new feature Wade In Water (src/Features/WadeInWater.*, features/Wade In Water): characters slow
  down in water. Code based on Wade In Water Redone by doodlum (MIT, Copyright (c) 2022 Tim); idea and default numbers from Loki's
  Wade In Water. No plugin, no spells. The "staging buffers are full" warning (HiZ Occlusion) is written once per 1000 times.
- 2.0.0-hold.22 (19 Dec 2026): Snow Deformation leaves no raised snow around the words the Greybeards write on the ground
  (Effects\GreybeardWords), which it used to cover (src/Features/SnowDeformation.*, ScanWords). Code only, no shader changed.
- 2.0.0-hold.23 (20 Dec 2026): a mod list can name the look it installed ([Look] sListLook in HoldShaders.ini). It is switched on once,
  when the name changes; after that what the player picks on the Presets page wins (src/Presets/UnifiedPresetCatalog.*,
  ApplyListLook). Code only, no shader changed.
- 2.0.0-hold.24 (22 Dec 2026): Open World (Seamless Skyrim) support. OneManMonkeySquad's Community Shaders patch for
  Seamless Skyrim (https://github.com/OneManMonkeySquad/CommunityShaders-Seamless, branch `seamless-portal-bs-2.0.7` at
  `a55da215e`, the patch Open World / Seamless Skyrim 0.14.0 ships for Bottled Shaders 2.0.7; GPL-3.0, the same licence as
  Community Shaders; written by OneManMonkeySquad) is merged in with its commits and authorship kept. It lets the Seamless
  Skyrim plugin draw the rooms behind load doors and the street seen from inside with Hold Shaders' lighting (the
  `SeamlessPortal_*` exports, `SeamlessData` at the end of the shared constant buffer, `Common/Seamless.hlsli`, portal data
  version 1, the version Seamless Skyrim 0.14.0 checks for in both the DLL and the shader file). It was first merged as
  hold.18 (15 Dec 2026, from `c359296`), which was never released; hold.19 to hold.23 were made without it, and all their
  changes stay. Merge changes by SethSaidThat: Snow Cover's map exclusion (hold.8) and the patch's merged-room exclusion
  both apply in `package/Shaders/Lighting.hlsl`; in `src/Features/PhysicalSky.cpp` upstream's sky-root turn of the sun and
  moons stays, and the merged street's own directions (already turned into the interior) replace it while the street
  shows; in `package/Shaders/Lighting.hlsl` the line `psout.Reflectance = float4(indirectLobeWeights.specular,
  psout.Diffuse.w);` stays as Community Shaders has it and the patch's turn-down of a merged room's reflections is applied
  on the line after it (same result), because other mods (Soaked Through) find their place in this shader by that line.
  Without the Seamless Skyrim plugin none of the new exports is called.
- 2.0.0-hold.25 (22 Dec 2026): three changes, one shader release.
  Hair: two guards from Community Shaders, ported to this line's `features/Hair Specular/Shaders/Hair/Hair.hlsli` and
  `package/Shaders/Lighting.hlsl`: PR #3583 "guard zero strand directions" (`ReorientTangent` and the flow-map strand
  direction no longer normalise a zero vector) and PR #3582 "guard Marschner along a strand" (`GetHairFacingNormal` with a
  fallback, used by Kajiya-Kay's facing normal, the Marschner ambient light direction and the hair ambient normal;
  `cosThetaD` floored at 0.05). Results for every other input are unchanged.
  Tree Wind: kojak747's Tree Wind feature from Community Shaders (GPL-3.0; `bae20c6e3` "feat: add Tree Wind feature (#2991)",
  `36e3bd779` (#3240), `129da0f8e` (#3238), `ff64d2512` (#3234), `7e53d43e8` (#3297): Tree Wind 1.0.0, before the shared Wind service), cherry-picked
  with authorship kept: `src/Features/TreeWind*`, `features/Tree Wind`, and its vertex offsets in `package/Shaders/Lighting.hlsl`,
  `Utility.hlsl` and `DistantTree.hlsl`. Merge changes by SethSaidThat: Lighting's vertex shader takes both the fur-shell
  instance id and the tree-wind vertex id when both apply; DistantTree's swayed billboards keep this line's cloud-scatter shadow
  term (`GetWorldShadow(..., cloudScatter)` at the rest position); the feature's page link is its Modhold page. It only runs when
  its add-on files (`Shaders/Features/TreeWind.ini`, `Shaders/TreeWind/TreeWind.hlsli`) are installed.
  Logging: `src/Features/PostProcessing/RaceMenuProbe.*` writes one snapshot to HoldShaders.log each time the RaceSex Menu opens
  (focus node and its parents, head bones, focus point and distance, autofocus, Depth of Field's focus, auto exposure values, a
  NaN/Inf count of the HDR frame). Reads only.
- 2.0.0-hold.26 (22 Dec 2026), Hold Windows: the folder `windows/` is Windows NG 1.1.2 by Ckw25
  (https://www.nexusmods.com/skyrimspecialedition/mods/203004, its "Windows NG - Source" file, GPL-3.0-or-later; COPYING and
  `windows/Notices` are its own notices, kept as they were), itself based on Seamless Skyrim by OneManMonkeySquad
  (https://github.com/OneManMonkeySquad/SeamlessSkyrim, GPL-3.0). `windows/data/LivingWindowsNG` is Windows NG 1.1.2's window
  tables as shipped in its main file. Changed by SethSaidThat (Modhold), 22 Dec 2026: the DLL is built as `HoldWindows.dll`
  (log `HoldWindows.log`, settings `HoldWindows.ini`, anchors `HoldWindows_Anchors*.ini`, views `HoldWindows_Views`); the window
  tables keep Windows NG's folder and format so Windows NG patches still load; it is off unless `[General] bEnabled=1` in
  HoldWindows.ini, and off it hooks nothing; it stays off when Windows NG's own WindowsNG.dll is installed too; its messages
  name Hold Windows and Hold Shaders; the push build builds it beside CommunityShaders.dll. It draws through this fork's
  SeamlessPortal patch (data version 1, the same `Seamless.hlsli`).
  Source of Hold Windows 1.1.2-hold.1 (HoldWindows.dll sha256 ca3115a6857e9250e8dc93b486c50ade29a48c54ba3111831d3876bfbdcf019d,
  built from commit 6d190bb13, whose `windows/` is the same as this tag's): tag `hold-windows-1.1.2-hold.1`,
  https://github.com/SethSaidThat/Hold-Shaders/tree/hold-windows-1.1.2-hold.1/windows
- 2.0.0-hold.26 (23 Dec 2026), report 967: Reverse Z hooks `BSGraphics::State::BuildCameraStateData` (Address Library 75711 /
  77520) at the game's own rel32 calls and jumps to it (`HookBuildCameraStateData` in src/Features/ReverseZ.cpp; on 1.7.104 the
  calls in SetCameraData, id 77503 +0x8B, and id 77506 +0x12E), no longer with a detour on the function's first bytes. The
  function's entry keeps the game's own bytes (1.7.104: `48 8B C4 48 89 58 08 48 89 68 10`), so Portal Spheres can hook it again;
  our thunk calls the entry, so its hook runs inside ours. With no such call found, the old entry detour is used.
- Hold Windows 1.1.2-hold.2 (23 Dec 2026), Modhold report 977: `LightScene::Clear` (windows/Live/src/Portal/LightScene.cpp)
  takes each light of a scene it lets go out of its shapes' light lists itself (`BSLight::ClearGeometryList`, Address Library
  101298 / 108285) before the removal. The removal leaves the pairs, and a light freed later stayed in the shapes' passes: a
  crash in BSEffectShader::SetupGeometry (ID 107527 + 0x4EA) drawing a room seen through a window. The same change as Seamless
  Skyrim commit 0724cc61 (19 Dec 2026, GPL-3.0). Source: tag `hold-windows-1.1.2-hold.2`,
  https://github.com/SethSaidThat/Hold-Shaders/tree/hold-windows-1.1.2-hold.2/windows
- Hold Windows 1.1.2-hold.3 (23 Dec 2026), cards F2631/F2632: with Open World 0.15.0 the windows no longer give up at
  kDataLoaded. SKSE calls kDataLoaded listeners in the order the DLLs loaded, HoldWindows before SeamlessSkyrim, so Open World's
  render hooks were not in yet ("Open World did not install the expected render hooks first"). windows/Live/src/main.cpp now
  shares at once when the hooks are already in (`Portal::Render::OpenWorldHooksIn`, a read-only check split out of
  `InstallShared` in windows/Live/src/Portal/PortalRender.cpp), else at the first kPreLoadGame, kNewGame or kPostLoadGame,
  or (a game started by coc from the main menu) the first Loading Menu close with Open World's hooks in (a MenuOpenCloseEvent
  sink that queues one SKSE task). A once-flag lets only the first of these install.
  Without Open World nothing changed. Source: tag `hold-windows-1.1.2-hold.3`,
  https://github.com/SethSaidThat/Hold-Shaders/tree/hold-windows-1.1.2-hold.3/windows
- Hold Windows 1.1.2-hold.4 (24 Dec 2026), Modhold report 1036 (card F2738): a logger only, no change to what is drawn.
  `LightScene::CheckPassLights` (windows/Live/src/Portal/LightScene.cpp), called right before a window or doorway view is
  drawn (PortalRender.cpp, RenderPortal), writes each freed light that a lit shape of the portal scene still has, in its light
  list or in a render pass, once, with its pointer, reference count and the shape; at most 40 a session. RemoteCell.cpp
  logs when a crossing's outer lights replace earlier ones without their disposal. Source: tag `hold-windows-1.1.2-hold.4`,
  https://github.com/SethSaidThat/Hold-Shaders/tree/hold-windows-1.1.2-hold.4/windows
