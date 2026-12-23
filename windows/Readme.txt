Windows NG 1.1.2
Skyrim Special Edition and Anniversary Edition for Windows x64

Watch the market from inside a shop or look in from the street.
Exposed panes catch rain, frost and snow. Give a nearby room a few
seconds to appear.

Installation

1. Install SKSE64 and Address Library for SKSE Plugins for your game
   version and store, plus the Microsoft Visual C++ x64 runtime.
2. Use MO2 or Vortex and install this archive as a separate mod.
   Confirm that SKSE/Plugins/WindowsNG.dll and the LivingWindowsNG
   folder are both enabled. Launch through SKSE64.
3. For an upgrade, disable the old package before installing this one.
   If the previous build supplied SeamlessSkyrim.dll, start a new game
   or restore a save and matching SKSE co-save from before that install.
   Keep separate profiles and backups. Never merge the packages.

Optional integration with Open World

Windows NG runs by itself. For Open World 0.15.0, install both mods as
separate entries. Use the SeamlessSkyrim.dll supplied by Open World.
The default Open World 0.15.0 settings work with Windows NG. Leave
bMerge=1 enabled. If you used an older setup, bMerge=0 still works.
After editing SeamlessSkyrim.ini, restart Skyrim through SKSE.

Open World decides which rooms and streets are loaded. Windows NG
uses those scenes for the view through the glass. A room that is
distant, locked or still loading can show the original glass until
its scene is ready. Windows NG leaves the Open World settings alone.
Check WindowsNG.log to see which mode loaded.

Game versions

Steam Skyrim Special Edition on Windows x64

Game       SKSE64
1.5.97     2.0.20
1.6.318    2.1.2
1.6.323    2.1.3
1.6.342    2.1.4
1.6.353    2.1.5
1.6.629    2.2.0
1.6.640    2.2.3
1.6.1130   2.2.5
1.6.1170   2.2.6
1.7.99     2.3.0
1.7.104    2.3.1

GOG 1.6.659 and 1.6.1179 are experimental. Use the GOG builds of SKSE64
and Address Library. These versions have only been checked offline.

Coverage

The survey maps 185 interiors in Skyrim, Dawnguard, Hearthfire and
Dragonborn. Some panes have an inside view only. Walls, furniture
and shutters may block the view. Replaced or moved buildings can
require a patch. Snowrim and Community Shaders are optional.

Credits

Windows NG by Ckw25. Based on Seamless Skyrim by OneManMonkeySquad.
Thanks to the CommonLibSSE, SKSE and Address Library contributors.
Distributed under GPL-3.0-or-later, without warranty. See COPYING.txt
and the included third-party notices.

Matching source and build instructions
Windows NG-1.1.2-Source.zip
