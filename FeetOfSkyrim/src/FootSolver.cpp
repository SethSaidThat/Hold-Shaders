#include "FootSolver.h"

#include "EngineLayout.h"
#include "Ground.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <excpt.h>
#include <format>
#include <string>

namespace FoS
{
	namespace
	{
		constexpr float         kSnapThroughUnits = 60.0f;
		constexpr std::uint32_t kSweepMask = 0xFFFF;
		constexpr std::uint32_t kStaleAge = 0x20000;

		bool OnSteepSlope(RE::Actor* a_actor, float a_limitDeg)
		{
			auto* controller = a_actor->GetCharController();
			if (!controller) {
				return false;
			}
			const float normalZ = controller->surfaceInfo.surfaceNormal.quad.m128_f32[2];
			return normalZ < std::cos(a_limitDeg * 0.017453292f);
		}

		int ScaleGainsTrack(std::uint64_t a_outputPP,
			float a_ascend, float a_descend, float a_planted, float a_raised)
		{
			__try {
				const std::uint64_t data = *reinterpret_cast<std::uint64_t*>(a_outputPP);
				if (!data) {
					return 0;
				}
				if (*reinterpret_cast<std::int32_t*>(data + layout::kOutputTrackCount) < layout::kGainsTrackFloats) {
					return 0;
				}
				const std::int16_t slot = *reinterpret_cast<std::int16_t*>(data + layout::kOutputGainsSlot);
				if (slot <= 0) {
					return 0;
				}
				auto* track = reinterpret_cast<float*>(data + static_cast<std::uint64_t>(static_cast<std::uint16_t>(slot)));
				for (int i = 0; i < layout::kGainsTrackFloats; ++i) {
					if (!(track[i] >= 0.0f && track[i] < 32.0f)) {
						return -1;
					}
				}
				track[1] *= a_ascend;
				track[2] *= a_descend;
				track[3] *= a_planted;
				track[4] *= a_raised;
				return 1;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return -2;
			}
		}

	}

	bool FootSolver::PreUpdate(RE::Actor* a_actor, void* a_driver, void* a_output, const OptionSet& a_opts)
	{
		bool pause = false;

		if (a_opts.edgeCushion) {
			auto* root = a_actor->Get3D();
			auto* cell = a_actor->GetParentCell();
			auto* world = cell ? cell->GetbhkWorld() : nullptr;
			if (root && world) {
				const bool probe = a_opts.debugLogging && a_actor == RE::PlayerCharacter::GetSingleton();
				float      probeZ[rig::kMaxLegs] = {};
				float      probeDz[rig::kMaxLegs] = {};

				std::scoped_lock guard(_lock);
				const std::uint32_t now = ++_pulse;
				if ((now & kSweepMask) == kSweepMask) {
					std::erase_if(_channels, [now](const auto& kv) {
						return now - kv.second.stamp > kStaleAge;
					});
				}
				auto& channel = _channels[reinterpret_cast<std::uint64_t>(a_driver)];
				channel.stamp = now;

				if (!channel.namesReady) {
					if (auto graph = rig::ActiveGraph(a_actor)) {
						const rig::RigView view = rig::GetView(graph.get());
						if (view.access == rig::Access::kOk) {
							channel.legCount = view.legCount;
							for (int i = 0; i < view.legCount; ++i) {
								channel.ankleName[i] = view.legs[i].ankleBone;
							}
							channel.namesReady = true;
						}
					}
				}

				if (channel.namesReady) {
					const auto window = static_cast<std::uint8_t>(std::clamp(a_opts.cushionFrames, 1.0f, 255.0f));
					int          edges = 0;
					std::uint8_t remaining = 0;
					for (int i = 0; i < channel.legCount; ++i) {
						if (channel.cushion[i] > 0) {
							--channel.cushion[i];
						}
						if (!channel.ankleName[i].empty()) {
							if (auto* ankle = root->GetObjectByName(channel.ankleName[i])) {
								bool        hit = false;
								RE::CFilter selfFilter;
								a_actor->GetCollisionFilterInfo(selfFilter);
								const float groundZ = ground::HeightUnder(world, ankle->world.translate, hit, selfFilter.filter);
								if (hit) {
									const std::uint8_t bit = static_cast<std::uint8_t>(1 << i);
									if (channel.primedMask & bit) {
										const float dz  = groundZ - channel.groundZ[i];
										const float adz = dz < 0.0f ? -dz : dz;
										probeDz[i] = dz;
										if (adz > kSnapThroughUnits) {
											channel.cushion[i] = 0;
										} else if (adz > a_opts.edgeThreshold) {
											if (channel.cushion[i] == 0) {
												++edges;
											}
											channel.cushion[i] = window;
										}
									}
									channel.groundZ[i] = groundZ;
									channel.primedMask |= bit;
									probeZ[i] = groundZ;
								}
							}
						}
						remaining = std::max(remaining, channel.cushion[i]);
					}

					pause = remaining > 0;

					if (edges > 0 && now - _lastReport > 120) {
						_lastReport = now;
						logger::info("[solve] step edge, IK paused for up to {} updates (driver={:#x})",
							window, reinterpret_cast<std::uint64_t>(a_driver));
					}

					if (probe && channel.legCount > 0) {
						std::string line = pause ? "[probe] paused" : "[probe]";
						for (int i = 0; i < channel.legCount; ++i) {
							line += std::format(" | L{} g={:.1f} dz={:+.2f} cu={}", i, probeZ[i], probeDz[i], channel.cushion[i]);
						}
						logger::info("{}", line);
					}
				}
			}
		}

		if (pause) {
			return false;
		}

		if (a_opts.adaptiveGains && a_output && OnSteepSlope(a_actor, a_opts.steepInclineDegrees)) {
			static std::atomic<bool> warned{ false };
			const int rc = ScaleGainsTrack(reinterpret_cast<std::uint64_t>(a_output),
				a_opts.steepAscendMult, a_opts.steepDescendMult, a_opts.steepPlantedMult, 1.0f);
			if (rc < 0 && !warned.exchange(true)) {
				logger::warn("[solve] gains track failed validation (rc={}); slope gains stay inert.", rc);
			}
		}
		return true;
	}
}
