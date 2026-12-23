#include "Portal/StreetStreaming.h"

#include <array>
#include <cstdlib>

namespace
{
	using namespace std::chrono_literals;

	void Check(bool pass)
	{
		if (!pass) std::abort();
	}

	struct Queue
	{
		volatile int queuedRefCount;
		volatile int criticalQueuedRefCount;
	};

	struct Cell
	{
		Queue* loadedData;
		const Cell& GetRuntimeData() const { return *this; }
	};
}

int main()
{
	Queue door{ 6139, 703 }, neighbour{ 0, 0 };
	Cell first{ &door }, second{ &neighbour };
	const std::array cells{ &first, &second };
	Portal::StreetStreaming street;

	// The two Breezehome queue totals. Long initial batches can finish
	// slowly, then an adjacent cell can be the last one to drain.
	Check(!street.TimedOut(1s, cells));
	Check(!street.TimedOut(8s, cells));
	door = { 119, 24 };
	Check(!street.TimedOut(11s, cells));
	Check(!street.TimedOut(12s, cells));
	door = { 0, 0 };
	neighbour = { 99, 24 };
	Check(!street.TimedOut(18s, cells));
	neighbour = { 110, 13 };  // Only the critical count is falling.
	Check(!street.TimedOut(25s, cells));
	neighbour = { 0, 0 };
	Check(!street.TimedOut(33s, cells));  // Last batch on the deadline.
	Check(!street.TimedOut(35s, cells));  // Quiet period.
	Check(street.TimedOut(41s, cells));   // Empty but no landscape.

	// A new attach does not inherit the previous deadline. A growing
	// or stuck critical queue cannot extend the initial wait.
	street = {};
	door = { 6139, 703 };
	Check(!street.TimedOut(8s, cells));
	door = { 6500, 710 };
	Check(street.TimedOut(12s, cells));
	street = {};
	Check(!street.TimedOut(8s, cells));
	door = { 300, 5 };
	Check(!street.TimedOut(10s, cells));
	Check(!street.TimedOut(17999ms, cells));
	Check(street.TimedOut(18s, cells));

	street = {};
	for (int i = 0; i <= 45; ++i) {
		door = { 100 - i, 1 };
		Check(street.TimedOut(std::chrono::seconds(i), cells) == (i == 45));
	}
	street = {};
	second.loadedData = nullptr;
	Check(!street.TimedOut(7s, cells));
	Check(street.TimedOut(8s, cells));
	second.loadedData = &neighbour;
	neighbour = { -1, 0 };
	Check(street.TimedOut(8s, cells));

	// Windhelm. The camera suspended player updates with 0.65 seconds
	// of quiet on the street. The deadline passed before the next tick.
	door = {};
	neighbour = {};
	street = {};
	Check(!street.TimedOut(9500ms, cells));
	Check(!street.TimedOut(10200ms, cells, true));
	Check(!street.TimedOut(18342ms, cells, true));
	Check(!street.TimedOut(20492ms, cells, true));
	Check(street.TimedOut(20842ms, cells, true));
	Check(street.TimedOut(25s, cells, true));

	// A pause can end just short of the moving drain deadline.
	street = {};
	door = { 51, 3 };
	Check(!street.TimedOut(1s, cells));
	door = {};
	Check(!street.TimedOut(10s, cells));
	Check(!street.TimedOut(10400ms, cells, true));
	Check(!street.TimedOut(17s, cells, true));
	Check(!street.TimedOut(18s, cells, true));
	Check(street.TimedOut(19500ms, cells, true));

	// Regular ticks, missing terrain, and a new pending reference
	// must not renew a deadline. Sample the adjacent cell as well.
	street = {};
	for (int i = 0; i < 120; ++i)
		Check(!street.TimedOut(i * 100ms, cells, true));
	Check(street.TimedOut(12s, cells, true));
	street = {};
	Check(!street.TimedOut(10s, cells, true));
	Check(street.TimedOut(18s, cells, false));
	for (Queue q : std::array<Queue, 3>{ Queue{1,0}, Queue{0,1}, Queue{-1,0} }) {
		street = {};
		neighbour = {};
		Check(!street.TimedOut(10500ms, cells, true));
		neighbour = q;
		Check(street.TimedOut(18s, cells, true));
		street = {};
		neighbour = {};
		Check(!street.TimedOut(10500ms, cells, true));
		Check(!street.TimedOut(18s, cells, true));
		neighbour = q;
		Check(street.TimedOut(18100ms, cells, true));
	}
	neighbour = {};
	street = {};
	Check(!street.TimedOut(10s, cells, true));
	Check(!street.TimedOut(44s, cells, true));
	Check(street.TimedOut(45s, cells, true));
}
