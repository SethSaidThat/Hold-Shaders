#include "Patches.h"

#include "EngineLayout.h"
#include "FootSolver.h"
#include "LegIk.h"
#include "Options.h"
#include "Planting.h"

#include <atomic>
#include <excpt.h>

namespace FoS::patches
{
	namespace
	{
		std::uint64_t ResolveHolder(std::uint64_t a_context, std::uint64_t* a_graph)
		{
			__try {
				const std::uint64_t character = *reinterpret_cast<std::uint64_t*>(a_context);
				if (!character) {
					return 0;
				}
				const std::uint64_t graph  = character - layout::kCharacterInGraph;
				const std::uint64_t holder = *reinterpret_cast<std::uint64_t*>(graph + layout::kGraphHolder);
				if (!holder) {
					return 0;
				}
				if (*reinterpret_cast<std::uint8_t*>(holder + layout::kHolderFormType) != layout::kActorCharacterFormType) {
					return 0;
				}
				*a_graph = graph;
				return holder;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0;
			}
		}

		template <class F>
		std::uintptr_t WriteCall(REL::RelocationID a_id, std::ptrdiff_t a_offset, F* a_hook)
		{
			const REL::Relocation<std::uintptr_t> site{ a_id, a_offset };
			return SKSE::GetTrampoline().write_call<5>(site.address(), reinterpret_cast<std::uintptr_t>(a_hook));
		}

		REL::Relocation<void(void*, void*, void*)> originalDriverUpdate;

		void DriverUpdateHook(void* a_driver, void* a_context, void* a_output)
		{
			const auto& opts = Options::GetSingleton()->Get();
			if (opts.enabled && a_context) {
				static std::atomic<bool> announced{ false };
				if (!announced.exchange(true)) {
					logger::info("[patch] driver update tap is live.");
				}
				std::uint64_t graph = 0;
				if (auto* actor = reinterpret_cast<RE::Actor*>(ResolveHolder(reinterpret_cast<std::uint64_t>(a_context), &graph))) {
					if (planting::IsHeld(actor) || planting::ShouldSuppress(actor, opts)) {
						return;
					}
					if (!planting::WithinIkRange(actor, opts.maxIkDistance)) {
						return;
					}
					if (opts.customSolver) {
						planting::DriverTick(actor, a_driver, false);
						LegIk::GetSingleton()->SolveOnPose(actor, reinterpret_cast<void*>(graph), a_driver, a_output, opts);
						return;
					}
					planting::DriverTick(actor, a_driver, true);
					if (!FootSolver::GetSingleton()->PreUpdate(actor, a_driver, a_output, opts)) {
						return;
					}
				} else if (opts.customSolver) {
					return;
				}
			} else if (opts.enabled && opts.customSolver) {
				return;
			}
			originalDriverUpdate(a_driver, a_context, a_output);
		}


		REL::Relocation<std::uintptr_t(void*, void*, void*, void*)> originalStairQuery;

		std::uintptr_t StairQueryHook(void* a_1, void* a_2, void* a_3, void* a_4)
		{
			const auto& opts = Options::GetSingleton()->Get();
			if (opts.enabled && opts.forceEnableOnStairs) {
				return 0;
			}
			return originalStairQuery(a_1, a_2, a_3, a_4);
		}

		REL::Relocation<std::uintptr_t(void*, void*, void*, void*)> originalGaitQuery;

		std::uintptr_t GaitQueryHook(void* a_1, void* a_2, void* a_3, void* a_4)
		{
			const auto& opts = Options::GetSingleton()->Get();
			if (opts.enabled && opts.forceEnableWhileMoving) {
				return 0;
			}
			return originalGaitQuery(a_1, a_2, a_3, a_4);
		}
	}

	void Apply()
	{
		const auto version = REL::Module::get().version();
		if (REL::Module::IsVR()) {
			logger::error(
				"Unsupported runtime {}; FeetOfSkyrim requires SE 1.5.97 or AE 1.6.x. Nothing was patched; the mod is inert.",
				version.string());
			return;
		}

		SKSE::AllocTrampoline(1u << 9);

		originalStairQuery   = WriteCall(layout::kStairPredicateCaller, OFFSET(0x160, 0x194), StairQueryHook);
		originalGaitQuery    = WriteCall(layout::kGaitPredicateCaller, OFFSET(0xcf, 0xc4), GaitQueryHook);
		originalDriverUpdate = WriteCall(layout::kSceneModifierCaller, OFFSET(0x62, 0x62), DriverUpdateHook);
		WriteCall(layout::kPairedSyncCaller, OFFSET(0x316, 0x2D6), DriverUpdateHook);
		WriteCall(layout::kPairedSyncCaller, OFFSET(0x4AE, 0x43F), DriverUpdateHook);

		logger::info("Runtime patches applied ({}).", version.string());
	}
}
