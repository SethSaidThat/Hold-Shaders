#pragma once

#include <cmath>
#include <cstdint>
#include <numbers>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>

namespace Portal::RoomRecord
{
	// SMLS v1 stores one door ID followed by four floats. Keep the wire
	// layout independent of the runtime's vector type and alignment.
	inline constexpr std::uint32_t kType = 0x524F4F4D;  // 'ROOM'
	inline constexpr std::uint32_t kVersion = 1;

	struct Placement
	{
		std::uint32_t door;
		float x, y, z, yaw;

		bool Valid() const
		{
			// Exterior cell indices are signed 16-bit. The stored yaw is the
			// player's heading plus a door rotation in [-pi, pi].
			constexpr float limit = 32768.f * 4096.f;
			return door && door != 0xFFFFFFFFu &&
			       x >= -limit && x < limit && y >= -limit && y < limit && z >= -limit && z < limit &&
			       std::abs(yaw) <= 4.f * std::numbers::pi_v<float>;
		}
	};
	static_assert(std::is_trivially_copyable_v<Placement> && sizeof(Placement) == 20);

	// The two locations are on opposite sides of a rigid door transform.
	// Compare distances from the respective doors, not raw coordinates.
	// Allow a whole cell of slack for differences in pivots and corrections.
	// A stale co-save can otherwise send the player across the same world.
	inline bool MatchesDoor(bool reciprocal, bool intoRoom, float loadedDistance, float savedDistance)
	{
		return reciprocal && intoRoom && std::abs(loadedDistance - savedDistance) < 4096.f;
	}

	template <class Stream>
	bool Write(Stream* a_stream, std::optional<Placement>& a_pending)
	{
		const auto room = std::exchange(a_pending, std::nullopt);
		return !room || (a_stream && room->Valid() && a_stream->WriteRecord(kType, kVersion, &*room, sizeof(Placement)));
	}

	// kSaveGame can run on a worker. Only copy plain values under the lock.
	// Never call the engine or the SKSE stream while holding it.
	class Snapshot
	{
	public:
		void Publish(std::optional<Placement> a_room)
		{
			std::scoped_lock guard(lock);
			current = a_room && a_room->Valid() ? a_room : std::nullopt;
		}

		bool Capture()
		{
			std::scoped_lock guard(lock);
			pending = current;
			return pending.has_value();
		}

		std::optional<Placement> Consume()
		{
			std::scoped_lock guard(lock);
			return std::exchange(pending, std::nullopt);
		}

		void Reset()
		{
			std::scoped_lock guard(lock);
			current.reset();
			pending.reset();
		}

	private:
		std::mutex lock;
		std::optional<Placement> current;
		std::optional<Placement> pending;
	};

	class Reader
	{
	public:
		template <class Stream>
		bool Load(Stream* a_stream)
		{
			// A second SMLS block can mean a second callback for one save.
			pending.reset();
			if (std::exchange(received, true) || !a_stream) return false;

			std::optional<Placement> candidate;
			std::uint32_t type{}, version{}, length{}, count{};
			while (a_stream->GetNextRecordInfo(type, version, length)) {
				// Allow unrelated chunks, but bound scanning of a damaged header.
				if (++count > 64) return false;
				if (type != kType) continue;
				if (candidate || version != kVersion || length != sizeof(Placement)) return false;
				Placement room{};
				if (a_stream->ReadRecordData(&room, sizeof(room)) != sizeof(room) || !room.Valid()) return false;
				candidate = room;
			}
			if (candidate) {
				const auto saved = candidate->door;
				if (!a_stream->ResolveFormID(saved, candidate->door) || !candidate->Valid()) return false;
			}
			pending = candidate;
			return true;
		}

		std::optional<Placement> Take()
		{
			received = false;
			return std::exchange(pending, std::nullopt);
		}

	private:
		bool received{};
		std::optional<Placement> pending;
	};
}
