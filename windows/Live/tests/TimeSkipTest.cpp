#include "../src/Portal/TimeSkip.h"
#include "../src/Portal/InteriorStreaming.h"
#include "../src/Portal/StreetStreaming.h"
#include "../src/Portal/WalkHandoff.h"
#include "../src/Portal/StreetGround.h"

#include <cassert>
#include <initializer_list>
#include <limits>

int main()
{
	using namespace Portal;
	constexpr ActorPolicy::Space streetOutside{ 0, 0x1A26F }, inn{ 0x1605E, 0 }, shopInterior{ 0x165A3, 0 };
	constexpr ActorPolicy::Passage market{ streetOutside, inn, 0x1A6F4, 0x16072, 1 };
	constexpr ActorPolicy::Passage tavern{ inn, streetOutside, 0x16072, 0x1A6F4, 1 };
	static_assert(WalkHandoff::NativeStreetArrival(market, inn, streetOutside));
	static_assert(!WalkHandoff::NativeStreetArrival(market, streetOutside, inn));
	static_assert(!WalkHandoff::NativeStreetArrival(tavern, inn, streetOutside));
	static_assert(!WalkHandoff::NativeStreetArrival(market, shopInterior, streetOutside));
	static_assert(!WalkHandoff::NativeStreetArrival({}, inn, streetOutside));
	// A schedule change must never defer the floor under a walking actor
	// or a cold cell required by a large reference outside the player grid.
	constexpr StreetGround::Grid exit{ 6, -2 };
	static_assert(StreetGround::StreamAfterSleep(exit, 2, { 4, -3 }, false, false));
	static_assert(!StreetGround::StreamAfterSleep(exit, 2, { 6, -1 }, false, false));
	static_assert(!StreetGround::StreamAfterSleep(exit, 2, { 8, -2 }, true, false));
	static_assert(!StreetGround::StreamAfterSleep(exit, 2, { 4, -3 }, false, true));
	static_assert(!StreetGround::StreamAfterSleep(exit, 2, { 9, -2 }, false, false));
	static_assert(!StreetGround::StreamAfterSleep(exit, 1, { 6, -1 }, false, false));
	static_assert(!StreetGround::StreamAfterSleep(exit, 0, exit, false, false));
	int footprints = 0;
	StreetGround::KeepFooting(24576.f, -4100.f, [&](int x, int y) {
		assert((x == 5 || x == 6) && (y == -1 || y == -2));
		++footprints;
	});
	assert(footprints == 4);
	StreetGround::KeepFooting(25725.f, -7631.f, [&](int x, int y) {
		assert(x == 6 && y == -2);
		++footprints;
	});
	assert(footprints == 5);
	{
		// At the Whiterun exit, the reference is in the centre of the
		// grid but a following actor's feet straddle the eastern edge.
		int streetWorld{}, roomWorld{};
		struct FootPosition { float x, y, z; };
		struct Walker {
			int* owner;
			FootPosition feet;
			int* GetHavokWorld() const { return owner; }
		} walker{ &streetWorld, { 32752.f, -7631.f, 100.f } };
		bool centre = false, inner = false, edge = false;
		const auto keep = [&](int x, int y) {
			assert(y == -2);
			if (x == 6) centre = true;
			if (x == 7) inner = true;
			if (x == 8) edge = true;
		};
		unsigned reads = 0;
		const auto feet = [&](Walker* body) { ++reads; return body->feet; };
		assert(StreetGround::KeepFooting(25725.f, -7631.f, keep));
		assert(centre && !inner && !edge);
		assert(StreetGround::StreamAfterSleep(exit, 2, { 8, -2 }, false, edge));
		assert(StreetGround::KeepControllerFooting(&walker, &roomWorld, feet, keep));
		assert(StreetGround::KeepControllerFooting(static_cast<Walker*>(nullptr), &streetWorld, feet, keep));
		assert(!edge && !reads);
		assert(StreetGround::KeepControllerFooting(&walker, &streetWorld, feet, keep));
		assert(centre && inner && edge && reads == 1);
		assert(!StreetGround::StreamAfterSleep(exit, 2, { 8, -2 }, false, edge));
		// An uncertain position must keep the default synchronous attach.
		walker.feet.x = std::numeric_limits<float>::quiet_NaN();
		assert(!StreetGround::KeepControllerFooting(&walker, &streetWorld, feet, keep));
		walker.feet = { 25725.f, -7631.f, std::numeric_limits<float>::infinity() };
		assert(!StreetGround::KeepControllerFooting(&walker, &streetWorld, feet, keep));
		assert(!StreetGround::KeepFooting(32768.f * 4096.f, 0.f, keep));
	}
	constexpr auto mare = StreetGround::FloorOwner(0x1A26F, { 6, -2 }, 1);
	constexpr auto skeever = StreetGround::FloorOwner(0x37EDF, { -16, 25 }, 1);
	static_assert(mare && mare->x == 6 && mare->y == 0);
	static_assert(skeever && skeever->x == -14 && skeever->y == 25);
	static_assert(!StreetGround::FloorOwner(0x1A26F, { 6, -1 }, 1)); // already in the grid
	static_assert(!StreetGround::FloorOwner(0x37EDF, { -15, 25 }, 1)); // already in the grid
	static_assert(!StreetGround::FloorOwner(0x37EDF, { -17, 25 }, 1)); // no borrowed floor
	static_assert(!StreetGround::FloorOwner(0x3C, { -16, 25 }, 1)); // unrelated worldspace
	static_assert(!StreetGround::FloorOwner(0x123456, { -16, 25 }, 1)); // custom world
	static_assert(!StreetGround::Covers({ INT32_MAX, 0 }, 2, { INT32_MIN, 0 }));
	static_assert(!StreetGround::Covers({ 0, 0 }, -1, { 0, 0 }));
	int* grid[25]{};
	assert(StreetGround::EmptyGrid(grid, 5));
	assert(StreetGround::EmptyGrid(grid, UINT32_MAX));
	int held{};
	grid[24] = &held;
	assert(!StreetGround::EmptyGrid(grid, 5));
	using Grid = StreetGround::Grid;
	constexpr auto lookup = [](std::uint32_t id) -> std::optional<Grid> {
		if (id == 0x37EF1) return Grid{ -14, 25 };
		if (id == 0x37F12) return Grid{ -13, 25 };
		if (id == 0x3F5F9) return Grid{ 6, 0 };
		return std::nullopt;
	};
	constexpr std::uint32_t crossing[]{ 2, 0x37EF1, 0x37F12 };
	constexpr std::uint32_t inGrid[]{ 2, 0x37EF1, 0x123456 };
	constexpr std::uint32_t invalid[]{ UINT32_MAX };
	constexpr std::uint32_t cloud[]{ 1, 0x3F5F9 };
	static_assert(StreetGround::NeedsNativeRead({ -16, 25 }, 2, crossing, lookup));
	static_assert(!StreetGround::NeedsNativeRead({ -16, 25 }, 3, crossing, lookup));
	static_assert(!StreetGround::NeedsNativeRead({ -16, 25 }, 2, inGrid, lookup));
	static_assert(!StreetGround::NeedsNativeRead({ 6, -2 }, 2, cloud, lookup));
	static_assert(!StreetGround::NeedsNativeRead({ 6, -2 }, 2, nullptr, lookup));
	static_assert(StreetGround::NeedsNativeRead({ -16, 25 }, 2, invalid, lookup));
	static_assert(!StreetGround::Supported({9, 12}, {12, 12}, true));
	static_assert(!StreetGround::Supported({11, 12}, {12, 12}, true));
	static_assert(StreetGround::Supported({12, 12}, {}, true));
	static_assert(StreetGround::Supported({}, {10, 12}, true));
	static_assert(!StreetGround::Supported({}, {}, true));
	using StreetGround::Body;
	static_assert(StreetGround::Classify(false, false, false, false) == Body::NoController);
	static_assert(StreetGround::Classify(true, false, false, false) == Body::OtherWorld);
	static_assert(StreetGround::Classify(true, true, true, false) == Body::Seated);
	static_assert(StreetGround::Classify(true, true, false, true) == Body::Swimming);
	static_assert(StreetGround::Classify(true, true, false, false) == Body::Walking);
	static_assert(!StreetGround::Supported({34, 35}, {5, 5}, true)); // live body above a gap
	static_assert(StreetGround::Supported({34, 34}, {5, 6}, true)); // inactive reference above a gap
	constexpr auto seam = [](float x, float) { return x != 0.f; };
	static_assert(!StreetGround::Footing(4, seam));
	static_assert(StreetGround::Footing(5, seam));
	static_assert(StreetGround::Footing(5, [](float, float y) { return y != 0.f; }));
	static_assert(!StreetGround::Footing(500, [](float x, float) { return x > 0.f; }));
	static_assert(!StreetGround::Footing(500, [](float, float) { return false; }));
	TimeSkip skip;
	using Change = TimeSkip::Change;
	{
		using namespace std::chrono_literals;
		struct Queue { int queuedRefCount, criticalQueuedRefCount; } queue{ 3, 0 };
		struct Cell {
			Queue* loadedData;
			Cell& GetRuntimeData() { return *this; }
		} cell{ &queue };
		Cell* cells[]{ &cell };
		const auto start = std::chrono::steady_clock::time_point{};
		TimeSkip wait;
		const auto attached = wait.LoadingNow(start);
		InteriorStreaming room;
		StreetStreaming street;
		assert(wait.BeginFrame(8.f, .016f) == Change::None);
		assert(!room.TimedOut(2s, &queue, 3, 0.f, 0.f, true));
		assert(!street.TimedOut(2s, cells));

		// The last queue sample still had work. No player update runs
		// while the menu is open, even if the loader drains the queue.
		wait.Menu(true, start + 2s);
		wait.Menu(true, start + 3s);
		queue.queuedRefCount = 0;
		assert(wait.LoadingNow(start + 20s) - attached == 2s);
		wait.Menu(false, start + 22s);
		assert(wait.BeginFrame(8.f, .016f) == Change::Cancelled);
		const auto resumed = wait.LoadingNow(start + 23s) - attached;
		assert(resumed == 3s && !room.TimedOut(resumed, &queue, 3, 0.f, 0.f, true));

		// A second wait advances game time. Neither the room nor the
		// street should expire, even beyond the street's 45 s limit.
		wait.Menu(true, start + 24s);
		const auto late = wait.LoadingNow(start + 31s);
		wait.Menu(false, start + 84s);
		assert(wait.BeginFrame(32.f, .016f) == Change::Advanced);
		const auto now = wait.LoadingNow(start + 85s);
		assert(now - late == 1s && now - attached == 5s);
		assert(!street.TimedOut(now - attached, cells));
		assert(!room.TimedOut(now - attached, &queue, 3, 0.f, 0.f, true));
		// Active loading still has the normal deadline.
		queue.queuedRefCount = 3;
		assert(room.TimedOut(wait.LoadingNow(start + 92s) - attached, &queue, 3, 3.f, 0.f, true));
		assert(street.TimedOut(wait.LoadingNow(start + 125s) - attached, cells));
		wait.Menu(true, start + 130s);
		wait.Forget();
		assert(wait.LoadingNow(start + 135s) == start + 135s && !wait.Suspended());
	}
	assert(skip.BeginFrame(23.99f, .016f) == Change::None);
	assert(skip.BeginFrame(24.001f, .016f) == Change::None);
	assert(!skip.Suspended());
	skip.Menu(true);
	skip.Menu(false); // cancelled, keep the previously supported street
	assert(skip.BeginFrame(24.002f, 0.f) == Change::None && skip.Suspended());
	assert(skip.BeginFrame(24.002f, .016f) == Change::Cancelled);
	assert(skip.BeginFrame(24.003f, .016f) == Change::None && !skip.Suspended());
	for (const float hours : { 25.f, 37.f, 61.f }) {
		bool groundFound = false;
		unsigned promotions = 0;
		const auto updateStreet = [&] {
			if (!groundFound && !skip.Suspended()) {
				groundFound = StreetGround::Supported({ 12, 12 }, {}, true);
				if (groundFound && !skip.Suspended()) ++promotions;
			}
		};
		skip.Menu(true);
		assert(skip.MenuOpen() && skip.Suspended());
		skip.Menu(false);  // no player updates during a vanilla wait
		assert(!skip.MenuOpen() && skip.Suspended());
		assert(skip.BeginFrame(hours, 0.f) == Change::None && skip.Suspended());
		assert(skip.BeginFrame(hours, .016f) == Change::Advanced && skip.Suspended());
		updateStreet(); // the menu is gone, but promotions are still suspended
		assert(!skip.MenuOpen() && !groundFound && promotions == 0);
		assert(skip.BeginFrame(hours, 0.f) == Change::None && skip.Suspended());
		updateStreet();
		assert(!groundFound && promotions == 0);
		assert(skip.BeginFrame(hours, .016f) == Change::None && !skip.Suspended());
		updateStreet();
		updateStreet();
		assert(groundFound && promotions == 1);
	}
	skip.Menu(true);
	assert(skip.BeginFrame(62.f, 1.f) == Change::None && skip.Suspended());
	skip.Menu(false);
	assert(skip.BeginFrame(62.f, .02f) == Change::Advanced);
	skip.Menu(true); // open again before resuming
	assert(skip.BeginFrame(62.f, .02f) == Change::None && skip.Suspended());
	skip.Forget();
	assert(skip.BeginFrame(1.f, .02f) == Change::None && !skip.Suspended());
	assert(skip.BeginFrame(13.f, .02f) == Change::Advanced && skip.Suspended()); // alternative wait UI
	assert(skip.BeginFrame(13.001f, .02f) == Change::None && !skip.Suspended());
	assert(!skip.WaitForStreet(true, true)); // advancing outdoors
	skip.Menu(true);
	skip.Menu(false);
	assert(skip.BeginFrame(13.002f, .02f, true) == Change::Cancelled);
	assert(!skip.WaitForStreet(true, true));
	assert(skip.BeginFrame(25.f, .02f, true) == Change::Advanced);
	assert(!skip.WaitForStreet(true, false)); // another room
	assert(!skip.WaitForStreet(false, true)); // gate
	assert(skip.WaitForStreet(true, true)); // first exit
	skip.Menu(true);
	skip.Menu(false);
	assert(skip.BeginFrame(25.f, .02f, true) == Change::Cancelled);
	assert(skip.WaitForStreet(true, true)); // cancel still owes the earlier exit
	skip.ReachedExterior(0x37EDF, -64527.f, 105386.f);
	for (int i = 0; i < 600; ++i) assert(skip.AtArrival(0x37EDF, -64527.f, 105386.f));
	assert(skip.AtArrival(0x37EDF, -64227.f, 105086.f));
	assert(!skip.AtArrival(0x37EDF, -64077.f, 105386.f));
	assert(!skip.AtArrival(0x37EDF, -64527.f, 105386.f));
	skip.ReachedExterior(0x1A26F, 0.f, 0.f);
	assert(!skip.AtArrival(0x37EDF, 0.f, 0.f));
	skip.ReachedExterior(0x1A26F, 0.f, 0.f);
	assert(!skip.AtArrival(0, 0.f, 0.f));
	skip.ReachedExterior(0x1A26F, 0.f, 0.f);
	assert(!skip.WaitForStreet(true, true));
	assert(skip.BeginFrame(37.f, .02f, true) == Change::Advanced);
	skip.Forget();
	assert(!skip.AtArrival(0x1A26F, 0.f, 0.f));
	assert(!skip.WaitForStreet(true, true));

	using namespace WalkHandoff;
	constexpr ActorPolicy::Passage shop{ {0, 0x1A26F}, {0x1DB4E, 0}, 0x1DB52, 0x1DB53, 5 };
	static_assert(CanSettle(shop, shop, true, true, 0.f));
	static_assert(!CanSettle(shop, {}, true, true, 0.f)); // unloaded
	static_assert(!CanSettle(shop, {shop.here, shop.there, shop.door, shop.linked, 6}, true, true, 0.f));
	static_assert(!CanSettle(shop, {shop.here, shop.there, 1, shop.linked, 5}, true, true, 0.f));
	static_assert(!CanSettle(shop, {{0, 0x37EDF}, shop.there, shop.door, shop.linked, 5}, true, true, 0.f));
	static_assert(!CanSettle(shop, shop, false, true, 0.f)); // controller replaced
	static_assert(!CanSettle(shop, shop, true, false, 0.f)); // scripted scene
	static_assert(!CanSettle(shop, shop, true, true, 8.f)); // moved independently
	struct Controller { float gravity, fallTime, fallStartHeight; };
	for (float z : { -3238.5f, -8040.6f }) {
		Controller c{ 1.f, 1.2f, 417.5f };
		Support(c, z);
		assert(c.fallStartHeight == z && c.fallTime == 0.f && c.gravity == 0.f);
	}
}
