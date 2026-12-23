#pragma once

#include <cstdint>

namespace Portal::RoomSpeech
{
	// A shop on the street we just left can remain loaded behind that
	// street's windows. Neither its local coordinates nor its speakers
	// belong to the interior that the listener has entered.
	constexpr bool SeparateRoom(std::uint32_t listenerRoom, std::uint32_t sourceRoom,
		std::uint32_t keptBehind, bool paused, bool merged)
	{
		return listenerRoom && sourceRoom && keptBehind && paused && !merged &&
		       sourceRoom != listenerRoom && keptBehind != listenerRoom;
	}

	enum class Action { leave, quiet, restore };

	constexpr Action Change(bool separate, bool inConversation, bool playing, bool alreadyQuiet)
	{
		if (!playing) {
			return Action::leave;
		}
		if (separate && !inConversation) {
			return alreadyQuiet ? Action::leave : Action::quiet;
		}
		return alreadyQuiet ? Action::restore : Action::leave;
	}
}
