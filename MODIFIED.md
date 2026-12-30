# Changes made by Modhold to Open Shaders 2.26.0

Open Shaders is by alandtse and contributors (https://github.com/alandtse/open-shaders, GPL-3.0 with the exceptions in EXCEPTIONS.md). This build is the tag v2.26.0 with one fix. It is not an official release.

29 December 2026: Skyrim 1.7.104 can free and reread all its plugin data after the start (Creations closed at the main menu, a save with another load order). Records that the plugin kept by address from data load were then freed memory, and the game could crash at the next load. The player, the default landscape texture sets, the far water tiles, the wind of shouts, dragons and shield charges, the last and locked weather, the beast race keyword, the landscape seams, the Survival Mode conditions and the lists and windows in the editor are now looked up again.

Only `src`, this file and `.github/workflows` differ from the tag. The author's own workflows are left out here, because they publish releases and open issues.
