#include "Portal/StreetReload.h"

#include <cassert>

using namespace Portal::StreetReload;

int main()
{
	constexpr unsigned riften = 0x16BB4, whiterun = 0x1A26F;
	constexpr Static house{ 0x3C5A1, 0x1234, riften, 42 };
	constexpr Static ground{ 0xD3641, 0x2345, riften, 42 };
	static_assert(house != Static{ house.ref, house.base + 1, riften, 42 });
	static_assert(house != Static{ house.ref, house.base, riften, 43 });
	Batch queue;
	unsigned visits = 0;
	auto ready = [&](const Static&) { ++visits; return true; };
	queue.Remember({ 0xFF000A33, house.base, riften, 42 });
	queue.Remember({ house.ref, 0xFF000123, riften, 42 });
	queue.Remember({ house.ref, house.base, 0, 42 });
	queue.Remember({ house.ref, house.base, 0xFF000123, 42 });
	assert(!queue.Size());

	queue.Remember(house);
	queue.Remember(ground);
	queue.Remember({ 0x56ABF, 0x3456, whiterun, 42 });
	queue.Update(riften, ready);
	assert(!visits && !queue.Active());
	queue.Loaded(riften);
	assert(queue.Size() == 2);
	queue.Update(riften, [](Static item) { return item == house; });
	assert(queue.Active() && queue.Size() == 1);
	queue.Update(riften, [&](Static item) { assert(item == ground); return ready(item); });
	queue.Update(riften, ready);
	assert(visits == 1 && !queue.Active());

	// Cancel on failed or indoor load, entering another world, and teardown.
	queue.Remember(house);
	queue.Loaded(0);
	assert(!queue.Active() && !queue.Size());
	queue.Remember(ground);
	queue.Loaded(riften);
	queue.Update(whiterun, ready);
	assert(!queue.Active() && visits == 1);
	queue.Remember(ground);
	queue.Loaded(riften);
	queue.Clear();
	queue.Update(riften, ready);
	assert(!queue.Active() && visits == 1);

	queue.Remember(house);
	queue.Loaded(riften);
	unsigned attempts = 0;
	for (int i = 0; i < 120; ++i) queue.Update(riften, [&](Static) { ++attempts; return false; });
	assert(!queue.Active() && !queue.Size() && attempts == 60);
}
