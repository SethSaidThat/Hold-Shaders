# Changes made by Modhold to Bottled Shaders 2.0.11

Bottled Shaders is by InTheBottle (https://github.com/InTheBottle/Bottled-Shaders, GPL-3.0). This build is his commit 014abd45f (2.0.11) with one fix.

29 December 2026: Skyrim 1.7.104 can free and reread all its plugin data after the start (Creations closed at the main menu, a save with another load order). The player, the default landscape texture sets and the default PBR landscape kept from data load were then freed memory, and the game crashed at the next load (SnowDeformation::IsActiveContext, called from UpdateField). The same was true for the far water tiles, the Night Eye effects, the last and the locked weather, the lists and windows of the editor, the beast race keyword, the road textures and the Survival Mode conditions. They are now read from the game again every frame, at a new game and after a load.
Files: see `git diff 014abd45f`.
