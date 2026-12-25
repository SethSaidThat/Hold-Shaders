# What Modhold changed
Buy Displayed Items NG 3.2 (GPL-3.0 with the modding exception, by its author; https://modholdmods.com/m/5200), 24 Dec 2026, by SethSaidThat (Modhold):
- src/Hooks.cpp: books that can be read (not spell tomes) keep the game's own Read; holding the key buys them. Before, the key was needed to read (report 1044).
- src/main.cpp: one log line naming this build, and the plugin record SKSE reads (the author's build tool made it by itself).
- src/UI.cpp: the two Save buttons no longer write the typed text over their own headings, and each has its own id.
- src/Settings.cpp: the Debug Logging setting sets the log level. Before, it was saved and never used.
- CMakeLists.txt, vcpkg.json: added, the source release had no build files. src/SKSEMenuFramework.h comes from github.com/QTR-Modding/SKSE-Menu-Framework-3-Example at build time.
- SKSE/Plugins/BuyDisplayedItems_Translation.ini: the four help texts about the key, toggle and sneak options say what they do for books.
