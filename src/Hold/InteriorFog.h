#pragma once

// Hold Shaders (Modhold, 2 Dec 2026): no fog inside buildings, fog kept in caves, dungeons, mines, ruins and sewers.
// Seth: "That should not be inside of interiors. Maybe like caves or something where it makes sense, but not inside of buildings."
namespace HoldInteriorFog
{
	// Once, at kDataLoaded: walks every interior cell from every plugin and turns its fog off when it is a building.
	// Changes the cells' lighting in memory only (nothing is written to plugins or saves).
	void Apply();
	// At a new game, before and after a save loads: Apply again when the game has read its cells again since (hold.28, F2952).
	void Refresh();
}
