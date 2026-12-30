# Changes made by Modhold to Rogue Shaders 1.6.0

Rogue Shaders is by opteron-x86 (https://github.com/opteron-x86/rogue-shaders, GPL-3.0 with the exceptions in EXCEPTIONS.md). It builds on Community Shaders and its contributors' work. This build is the tag rs-1.6.0 with one fix. It is not an official release.

29 December 2026: Skyrim 1.7.104 can free and reread all its plugin data after the start (Creations closed at the main menu, a save with another load order). Records that the plugin kept by address from data load were then freed memory, and the game could crash at the next load. The player, the default landscape texture sets, the far water tiles, the road and ground textures for snow, the objects replaced by storm clouds, the beast race keyword, the Survival Mode conditions, the last and locked weather, the sky region saved by the weather lock and the lists and records in the editor are now looked up again.

Only `src`, this file, `.github/workflows` and one line of `cmake/XSEPlugin.cmake` differ from the tag. That line lets the build go on when the compiler gives a warning. The author's own workflows are left out here, because they publish releases and open issues.
