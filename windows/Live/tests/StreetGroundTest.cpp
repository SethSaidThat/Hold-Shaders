#include "../src/Portal/StreetGround.h"

using Portal::StreetGround::Supported;

// A street with collision below the people must not wait on suspended clutter.
static_assert(Supported({ 4, 4 }, { 4, 8 }));
static_assert(Supported({ 3, 4 }, { 0, 12 }));
static_assert(!Supported({ 2, 4 }, { 12, 12 }));
static_assert(!Supported({ 0, 1 }, { 12, 12 }));
static_assert(!Supported({}, { 8, 12 }));
static_assert(Supported({}, { 9, 12 }));
static_assert(!Supported({}, {}));

// The Bits and Pieces shopfront covers the wood pile but the street
// supporting it belongs to SolitudeBase, another cell to the east.
constexpr auto owner = Portal::StreetGround::FloorOwner(0x37EDF, { -16, 25 }, 1);
static_assert(owner && owner->x == -14 && owner->y == 25);
static_assert(!Portal::StreetGround::FloorOwner(0x37EDF, { -15, 25 }, 1));
constexpr auto corner = Portal::StreetGround::PatrolCorner(0x37EDF, { -16, 25 }, 1);
static_assert(corner && corner->x == -14 && corner->y == 26);
static_assert(!Portal::StreetGround::PatrolCorner(0x37EDF, { -15, 25 }, 1));
static_assert(!Portal::StreetGround::PatrolCorner(0x37EDF, { -16, 24 }, 1));
static_assert(!Portal::StreetGround::PatrolCorner(0x1A26F, { -16, 25 }, 1));
static_assert(!Supported({ 9, 12 }, { 12, 12 }, true));
static_assert(!Supported({ 22, 23 }, {}, true));
static_assert(Supported({ 23, 23 }, {}, true));

int main() {}
