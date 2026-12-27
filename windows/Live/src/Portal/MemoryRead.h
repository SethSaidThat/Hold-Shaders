// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Portal/MemoryRoom.h"

namespace Portal
{
	// Windows' own numbers, main thread only.
	[[nodiscard]] MemoryReading ReadMemory();
}
