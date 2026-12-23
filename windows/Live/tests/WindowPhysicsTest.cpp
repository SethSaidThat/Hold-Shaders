#include "../src/Portal/WindowPhysics.h"

constexpr bool TestWindowFrame()
{
	Portal::WindowFrame frame{};
	constexpr unsigned shop = 0x16A10, street = 0x37EE9;
	if (frame.Consume(shop, false, false)) return false;
	frame.Ready(shop, .016f);
	if (frame.Consume(shop, true, false) || frame.Consume(shop, false, false)) return false;
	frame.Ready(shop, .016f);
	if (frame.Consume(shop, false, true)) return false;
	frame.Ready(shop, .016f);
	if (frame.Consume(street, false, false)) return false;
	frame.Ready(street, .016f);
	frame.Begin();
	if (frame.Consume(street, false, false)) return false;
	frame.Ready(shop, 0.f);
	if (frame.Consume(shop, false, false)) return false;
	frame.Ready(shop, .016f);
	return frame.Consume(shop, false, false) && !frame.Consume(shop, false, false);
}
static_assert(TestWindowFrame());
int main() {}
