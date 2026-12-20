#pragma once

#include "Rig.h"

namespace FoS::diag
{
	int  ReadLegs(RE::Actor* a_actor, rig::LegSlot (&a_out)[rig::kMaxLegs]);
	void DumpLegTable(RE::Actor* a_actor);
}
