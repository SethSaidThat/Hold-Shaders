#include "Portal/WhiterunGlass.h"

using namespace Portal::WhiterunGlass;
static_assert(Gallery(0x165A3) && Gallery(0x80C6A) && Gallery(0x165A7));
static_assert(!Gallery(0x4A376) && !Gallery(0x010165A3));
static_assert(Interior(0x165A3, 0xD06CD) && Interior(0x165A3, 0x878C1));
static_assert(Interior(0x80C6A, 0x87801) && !Interior(0x80C6A, 0xD06CD));
static_assert(Interior(0x165A7, 0x73B89) && Interior(0x165A7, 0x73B8A));
static_assert(Interior(0x165A7, 0x73BFF));
static_assert(Interior(0x165A7, 0x73C40) && Interior(0x165A7, 0x73C1A) && Interior(0x165A7, 0x73C17));
static_assert(!Interior(0x165A3, 0x73C40) && !Interior(0x165A7, 0x87801));
static_assert(CastleShell(0x165A3, 0x56ABF, 0x56ABC) && CastleShell(0x165A3, 0x56AC0, 0x56ABB));
static_assert(CastleShell(0x80C6A, 0x8FC42, 0x8FC41) && CastleShell(0x80C6A, 0x56AC2, 0x56ABD));
static_assert(!CastleShell(0x165A3, 0x56ABF, 0x56ABB) && !CastleShell(0x80C6A, 0x56ABF, 0x56ABC));
static_assert(!Separate(0, 0, 120, 450) && !Separate(59, 224, 120, 450));
static_assert(Separate(60, 0, 120, 450) && Separate(0, 225, 120, 450));
static_assert(Interior(0x165B3, 0x5D1D1));
static_assert(!Interior(0x165B3, 0x5D610) && !Interior(0x165B3, 0x5D614));
int main() {}
