#include "../src/Portal/ShadowQueue.h"
#include <cassert>

int main()
{
	using namespace Portal::ShadowQueue;
	static_assert(kResult + 6 == kResume);
	static_assert(expected[kResult] == 0x48 && expected[kResult + 3] == 0x48);
	static_assert(expected[kResume] == 0x89);
	assert(Recognized(expected));
	for (std::size_t i = 0; i < expected.size(); ++i) {
		assert(!Recognized(std::span(expected).first(i)));
		auto changed = expected;
		changed[i] ^= 1;
		assert(!Recognized(changed));
	}
}
