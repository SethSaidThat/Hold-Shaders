#pragma once

// Log helpers: a cell as one line, and which cells the engine keeps loaded and simulated.
namespace Probe
{
	// Summarize loaded interiors and high-process actor cells after a load.
	void DumpWorldState(std::string_view a_reason);
	std::string DescribeCell(RE::TESObjectCELL* a_cell);
}
