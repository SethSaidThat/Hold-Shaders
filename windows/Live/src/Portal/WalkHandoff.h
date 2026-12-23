#pragma once

#include "ActorPolicy.h"
#include <array>
#include <cmath>

namespace Portal::WalkHandoff
{
	// A doorway connects two independently built floors. Store heights
	// in the destination frame, along the horizontal walk, never in world Z.
	struct Footing
	{
		static constexpr int last = 24;
		static constexpr float miss = -1.e9f;
		std::array<float, last + 1> height{};
		float length{};
		bool ready{};

		bool Fill(float distance)
		{
			if (!(distance > 0.f) || height[0] == miss || height[last] == miss) return false;
			int previous = 0;
			for (int i = 1; i <= last; ++i) {
				if (height[i] == miss) continue;
				const float rise = height[i] - height[previous];
				const float span = distance * (i - previous) / last;
				if (!(std::abs(rise) <= 12.f + .6f * span) || span > 66.f) return false;
				for (int j = previous + 1; j < i; ++j)
					height[j] = height[previous] + rise * (j - previous) / (i - previous);
				previous = i;
			}
			length = distance;
			ready = true;
			return true;
		}
		float At(float travelled) const
		{
			if (!(travelled > 0.f)) return height[0];
			if (travelled >= length) return height[last];
			const float pos = travelled * last / length;
			const int n = static_cast<int>(pos);
			if (n >= last) return height[last];
			return height[n] + (height[n+1] - height[n]) * (pos - n);
		}
	};

	// A dog can be in a full-body idle even while its Speed reads 90.
	// Require evidence of an alternating paw cycle before advancing.
	struct PawCycle
	{
		float front{}, back{}, still{}, retry{}, hold{};
		bool sampled{}, moving{}, held{};
		bool Tick(float dt, float f, float b, bool idle)
		{
			if (!(dt > 0.f)) return false;
			float df = std::abs(f - front), db = std::abs(b - back);
			const bool spread = std::abs(f) > 7.f || std::abs(b) > 7.f || df > 5.f || db > 5.f;
			const bool active = sampled && !idle && spread && (df > 9.f*dt || db > 9.f*dt);
			front = f;
			back = b;
			sampled = true;
			still = active ? 0.f : still + dt;
			if (active) moving = true;
			held = idle || !moving || still > .135f;
			hold = held ? hold + dt : 0.f;
			retry += dt;
			if (!held || retry < .21f) return false;
			retry = 0.f;
			return true;
		}
	};

	// A weapon draw can hold the feet wide apart after the actor has
	// reached the native landing. The extra space is optional.
	struct LandingStance
	{
		float lead{}, seconds{};
		bool sampled{};
		constexpr bool Planted(bool landed, float feet, float delta)
		{
			if (!landed || !(delta > 0.f)) {
				sampled = false;
				seconds = 0.f;
				return false;
			}
			const float shift = feet - lead;
			if (!sampled || !(shift > -2.f && shift < 2.f)) {
				lead = feet;
				seconds = 0.f;
			} else seconds += delta < .1f ? delta : .1f;
			sampled = true;
			return seconds >= .13f;
		}
	};

	// The native package sometimes starts and stops on its landing marker.
	// Its stop event puts the graph in idle even while it samples a walk
	// speed. The stop can arrive after the movement flag clears. Check the
	// actual separation of the feet over a short interval as well.
	struct Stride
	{
		float elapsed{};
		bool wasMoving{};
		float held{};
		float lastLead{};
		bool tracked{};
		float sampleAt{};
		float low{}, high{};
		bool sampled{};

		constexpr bool Tick(float delta, bool moving, float lead, bool hasFeet)
		{
			if (!(delta > 0.f)) {
				return false;
			}
			const float step = delta < .1f ? delta : .1f;
			const bool stopped = wasMoving && !moving;
			wasMoving = moving;
			// Near a neutral stance both feet should be passing one another.
			// If instead the pose settles, let the graph catch up without
			// sliding the character. Cap the hold for unusual skeletons.
			const float change = lead - lastLead;
			const bool idle = !moving && hasFeet && tracked && lead > -19.f && lead < 19.f &&
				change > -30.f * step && change < 30.f * step;
			if (idle && held + step <= .4f) {
				held += step;
			} else {
				elapsed += step;
			}
			tracked = hasFeet;
			lastLead = lead;
			if (hasFeet) {
				if (!sampled || lead < low) low = lead;
				if (!sampled || lead > high) high = lead;
				sampled = true;
			}
			const float age = elapsed + held;
			if (!stopped && age - sampleAt < .12f) {
				return false;
			}
			const bool resume = stopped || (!moving && (age < .55f || idle || (sampled && high - low < 8.f)));
			sampleAt = age;
			sampled = false;
			return resume;
		}

		// Integrate a short acceleration only for actors who stopped at the
		// door. Preserve the incoming pace of actors already in stride.
		constexpr float Distance(float pace, bool fromRest) const
		{
			constexpr float blend = .16f;
			if (!fromRest) {
				return pace * elapsed;
			}
			return pace * (elapsed < blend ? .5f * elapsed * elapsed / blend : elapsed - .5f * blend);
		}
	};

	constexpr bool CanStart(const ActorPolicy::Passage& door, ActorPolicy::Space before,
		ActorPolicy::Space after, bool passable)
	{
		return passable && door.Connects(before, after);
	}

	// A locked or closing door can end a visual stride, but the actor
	// already arrived on the far marker. A replaced or scripted pair
	// has no marker that this old stride can still claim.
	enum class Access { Invalid, Closed, Open };

	constexpr Access CheckDoor(bool attached, bool reciprocal, bool blocked, bool locked, bool passable)
	{
		if (!attached || !reciprocal || blocked) return Access::Invalid;
		return locked || !passable ? Access::Closed : Access::Open;
	}

	// Skyrim can transfer a trailing companion before it reaches the
	// normal activate distance. The wider observation area is only for
	// a teammate behind an existing walk, never an unrelated teleport.
	constexpr float ApproachRadius(bool trailing)
	{
		return trailing ? 320.f : 260.f;
	}

	constexpr bool TrailingApproach(float approach, float depth, float lateral, float width,
		float exit, float distance, float heightChange)
	{
		return approach >= 200.f && approach < ApproachRadius(true) &&
		       depth > 0.f && lateral >= 0.f && lateral <= width && lateral <= 72.f &&
		       exit >= 0.f && exit < 112.f && distance >= 0.f && distance < 400.f &&
		       heightChange >= 0.f && heightChange < 72.f;
	}

	// Use a second supported landing only on the inside of an open
	// doorway. Never put a follower back on an occupied marker.
	constexpr bool CanTrail(float gap, float side, float depth, float length, bool supported)
	{
		// At the approach the two paths may be offset. Check the actual
		// horizontal separation, and only admit a leader ahead within
		// 45 degrees. Advance still waits for full longitudinal clearance
		// as the paths converge, without catching up in a single frame.
		return supported && gap >= 0.f && side >= -gap && side <= gap &&
		       gap * gap + side * side >= 56.f * 56.f && depth >= 14.f && length >= 48.f;
	}
	// The engine can transfer two followers almost together. Do not
	// put their controllers in the same space to reconstruct the walk.
	constexpr bool WaitForSpace(float gap, float side, float depth, float length, bool supported)
	{
		return supported && depth >= 14.f && length >= 110.f &&
		       gap >= -40.f && gap < 56.f && side >= -56.f && side <= 56.f &&
		       gap * gap + side * side < 56.f * 56.f;
	}
	enum class QueueStep { Hold, Start, Release };
	constexpr QueueStep SpaceAhead(float gap, float time, bool sameRoom, bool space)
	{
		if (!sameRoom || !(time >= 0.f && time < 1.6f)) return QueueStep::Release;
		if (gap < 60.f) return QueueStep::Hold;
		return gap >= 60.f && space ? QueueStep::Start : QueueStep::Release;
	}

	// Limit a step by the leader's observed progress. Never bank the
	// missing distance for a later frame when the leader walks on.
	constexpr float Advance(float requested, float gap)
	{
		return !(gap > 56.f) ? 0.f : requested > gap - 56.f ? gap - 56.f : requested;
	}
	constexpr bool LandingOccupied(float horizontal, float vertical)
	{
		return horizontal < 56.f && vertical < 80.f;
	}

	constexpr bool LeaveNative(bool busy, bool occupied)
	{
		return busy || occupied;
	}

	// On the player's street Skyrim has already started the actor's next
	// path. Rewinding the controller through a second actor can launch it,
	// and a later synthetic moveStop can idle a graph that is walking away.
	constexpr bool NativeStreetArrival(const ActorPolicy::Passage& door, ActorPolicy::Space before,
		ActorPolicy::Space after)
	{
		return door.Valid() && door.here.world && door.there.room &&
		       before == door.there && after == door.here;
	}

	// A room can retire while the visual walk is still in the wall. A
	// replaced door, controller, animation scene or script takes precedence.
	constexpr bool CanSettle(const ActorPolicy::Passage& walk, const ActorPolicy::Passage& current,
		bool ownsController, bool ordinaryAI, float drift)
	{
		return walk.Valid() && walk == current && ownsController && ordinaryAI && drift >= 0.f && drift < 8.f;
	}

	// A doorway maps two unrelated height origins. Any fall measured from
	// the original cell is meaningless on the short, supported walk.
	template <class Controller>
	constexpr void Support(Controller& controller, float height)
	{
		controller.gravity = 0.f;
		controller.fallTime = 0.f;
		controller.fallStartHeight = height;
	}

	// A cancelled stride owns only the zero it wrote on this controller.
	// Preserve an independent gravity change or a replacement controller.
	template <class Controller>
	constexpr bool Release(Controller* current, const Controller* held, float original)
	{
		if (!current || current != held || current->gravity != 0.f) return false;
		current->gravity = original;
		return true;
	}

	// The door image and the local mask must agree on the overlap. Allow
	// room for the back of the body and carried equipment, even after the
	// actor's origin has crossed the threshold.
	constexpr float ArrivalDepth(const ActorPolicy::Passage& walk, const ActorPolicy::Passage& active,
		ActorPolicy::Space destination, float signedDepth)
	{
		constexpr float padding = 80.f;
		if (!active.Valid() || walk != active || destination != active.here ||
			!(signedDepth > -padding && signedDepth < 400.f)) {
			return 0.f;
		}
		return signedDepth + padding;
	}

	// Only the same live door pair can return an interrupted walk to its
	// engine marker. A regular reset (no crossing) must never move anyone.
	constexpr bool CanFinish(const ActorPolicy::Passage& walk, const ActorPolicy::Passage& crossing,
		bool currentWalk, bool sameController)
	{
		return currentWalk && sameController && crossing.Valid() && walk == crossing;
	}
}
