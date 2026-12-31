#include "Portal/LightScene.h"
#include "Hooks.h"
#include "Portal/DeadLight.h"

#include <intrin.h>

#include "Portal/PortalRender.h"

namespace
{
	// Main thread. The scene in slot 3, and the empty one registered there while no space is shown
	// (it never has a space under it, so it is safe to use again and again).
	RE::ShadowSceneNode* registered = nullptr;
	std::atomic_uint32_t sceneThread{};
	// Shader passes borrow the scenes' sun lights for the lifetime of the
	// process. Keep the reusable pool alive for that same interval. A static
	// NiPointer destructor at DLL detach calls the scene destructor after
	// Skyrim has destroyed the renderer and its heap.
	struct ScenePool
	{
		RE::NiPointer<RE::ShadowSceneNode> idle;
		RE::NiPointer<RE::ShadowSceneNode> disposal;
		std::vector<RE::NiPointer<RE::ShadowSceneNode>> retired;
		std::vector<RE::NiPointer<RE::ShadowSceneNode>> holding;
	};
	ScenePool& Pool()
	{
		static auto* pool = new ScenePool;
		return *pool;
	}
	// Every scene of ours carries this name (its interned data), so it can be recognised on any
	// thread without a list to lock.
	std::atomic<const char*> ourName = nullptr;

	bool IsUnder(const RE::NiAVObject* a_object, const RE::NiAVObject* a_ancestor)
	{
		for (auto* node = a_object; node; node = node->parent) {
			if (node == a_ancestor) {
				return true;
			}
		}
		return false;
	}

	template <class F>
	void ForEachLight(RE::ShadowSceneNode* a_scene, F&& a_func)
	{
		auto& data = a_scene->GetRuntimeData();
		for (auto& light : data.activeLights) {
			if (light) {
				a_func(light.get());
			}
		}
		for (auto& light : data.activeShadowLights) {
			if (light) {
				a_func(light.get());
			}
		}
	}

	// The scene's light update, as Main::RenderPlayerView runs it for every registered scene
	// (ID 36559 + 0x194, through ID 106337), with the same second argument.
	void UpdateLights(RE::ShadowSceneNode* a_scene)
	{
		REL::Relocation<void (*)(RE::ShadowSceneNode*, void*)> updateLights{ REL::RelocationID(99701, 106335) };
		REL::Relocation<void***>                               viewer{ REL::RelocationID(528077, 415022) };
		updateLights(a_scene, *viewer ? **viewer : nullptr);
	}
}

namespace Portal::LightScene
{
	RE::NiPointer<RE::ShadowSceneNode> Create()
	{
		// A retired one first (Retire): never freed, each new one was ~3.4 MB more for the session
		// (most of it its sun's shadow light), every space attached.
		auto& retired = Pool().retired;
		if (!retired.empty()) {
			auto scene = std::move(retired.back());
			retired.pop_back();
			return scene;
		}
		// Same construction as the engine's own light scenes (Main init ID 36554, menu-3D
		// ID 52726): engine heap, ctor ID 106320 with the world scene's capacities.
		using ctor_t = RE::ShadowSceneNode* (*)(void*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t);
		REL::Relocation<ctor_t>            ctor{ REL::RelocationID(99686, 106320) };
		RE::NiPointer<RE::ShadowSceneNode> scene(ctor(RE::malloc(0x308), 0x100, 4, 4, 0x4000, 0x80, 0x10));
		// Shaders look the active light scene up by this index (fog via ID 105637); only drawn once
		// registered there (Show).
		scene->GetRuntimeData().sceneGraphIndex = kSlot;
		scene->name = "SeamlessPortalScene";
		ourName = scene->name.data();
		return scene;
	}

	void Show(RE::ShadowSceneNode* a_scene)
	{
		if (Portal::Render::OpenWorldActive()) {
			// WindowPass restores the exact owner slot before the world pass resumes.
			RE::BSShaderManager::State::GetSingleton().shadowSceneNode[kSlot] = a_scene;
			return;
		}
		auto& idle = Pool().idle;
		if (!a_scene) {
			if (!idle) {
				idle = Create();
			}
			a_scene = idle.get();
		}
		if (a_scene == registered) {
			return;
		}
		// Slot 3 (0 world, 1 menu-3D, 2/3 free): an unregistered index crashed the first frame. On
		// game load/reset the engine clears the lights of every registered scene (ID 13280).
		REL::Relocation<void (*)(std::uint32_t, RE::ShadowSceneNode*)> registerScene{ REL::RelocationID(98982, 105635) };
		registerScene(kSlot, a_scene);
		registered = a_scene;
		sceneThread.store(REX::W32::GetCurrentThreadId(), std::memory_order_relaxed);
	}

	void ParkForShutdown()
	{
		// A street can still occupy the lighting slot when the game starts
		// unloading the world. Never allocate or detach a cell at this point.
		if (sceneThread.load(std::memory_order_relaxed) != REX::W32::GetCurrentThreadId()) return;
		auto* idle = Pool().idle.get();
		if (idle && registered && registered != idle &&
		    RE::BSShaderManager::State::GetSingleton().shadowSceneNode[kSlot] == registered) {
			Show(idle);
			logger::info("portal: parked the light scene for shutdown");
		}
	}

	RE::ShadowSceneNode* Get()
	{
		if (Portal::Render::OpenWorldActive())
			return RE::BSShaderManager::State::GetSingleton().shadowSceneNode[kSlot];
		if (!registered) {
			Show(nullptr);
		}
		return registered;
	}

	bool Shown(const RE::ShadowSceneNode* a_scene)
	{
		return a_scene && a_scene == registered && a_scene != Pool().idle.get();
	}

	namespace
	{
		// One render pass, read through SEH as well: a freed pass must not take the logger down with it.
		struct PassRead
		{
			static constexpr std::uint32_t kLights = 16;
			const RE::BSRenderPass*        next;
			const RE::BSLight*             lights[kLights];
			std::uint32_t                  count;
			std::uint32_t                  technique;
			bool                           read;
		};
		void ReadPass(const RE::BSRenderPass* a_pass, PassRead& a_out)
		{
			a_out.next = nullptr;
			a_out.count = 0;
			a_out.technique = 0;
			a_out.read = false;
			__try {
				a_out.next = a_pass->next;
				a_out.technique = a_pass->passEnum;
				const auto        lights = a_pass->sceneLights;
				const std::uint32_t count = lights ? a_pass->numLights : 0;
				for (std::uint32_t i = 0; i < count && i < PassRead::kLights; ++i) {
					a_out.lights[i] = lights[i];
					a_out.count = i + 1;
				}
				a_out.read = true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				a_out.next = nullptr;
			}
		}
	}

	namespace
	{
		// F3670: the last lights taken out of the game's add queue.
		DeadLight::Taken takenLights;

		void NoteTaken(RE::ShadowSceneNode* a_from, const RE::BSLight* a_light, bool a_kept)
		{
			auto* niLight = a_light->light.get();
			auto* ref = niLight ? niLight->GetUserData() : nullptr;
			for (auto* node = niLight ? niLight->parent : nullptr; node && !ref; node = node->parent) {
				ref = node->GetUserData();
			}
			std::size_t again = 0, leaving = 0;
			{
				auto&               data = a_from->GetRuntimeData();
				RE::BSSpinLockGuard locker(data.lightQueueLock);
				const auto          same = [&](const RE::NiPointer<RE::BSLight>& a_other) { return a_other.get() == a_light; };
				again = std::ranges::count_if(data.unk190, same);
				leaving = std::ranges::count_if(data.lightQueueRemove, same);
			}
			// One of the owners counted is our own list of taken lights.
			const auto what = std::format("light {:X} \"{}\" of {:08X}, {}, {} owner(s), {} time(s) in the game's list of lights to look at again, {} in its list of lights to remove",
				reinterpret_cast<std::uintptr_t>(a_light), niLight && niLight->name.c_str() ? niLight->name.c_str() : "", ref ? ref->GetFormID() : 0,
				a_kept ? "moved into the portal's scene" : "let go: the portal's scene has one for it already", a_light->GetRefCount(), again, leaving);
			takenLights.Add(a_light, what);
			static DeadLight::OncePerSecond line;
			if (!a_kept && line(ref ? ref->GetFormID() : 0)) {
				logger::info("portal:   {}", what);
			}
		}
	}

	void CheckRefreshQueue(RE::ShadowSceneNode* a_scene)
	{
		static int written = 0;
		if (!a_scene || written >= 10) {
			return;
		}
		auto&               data = a_scene->GetRuntimeData();
		RE::BSSpinLockGuard locker(data.lightQueueLock);
		for (std::uint32_t i = 0; i < data.unk190.size() && written < 10; ++i) {
			const void* light = data.unk190[i].get();
			if (!light) {
				continue;
			}
			const auto read = DeadLight::Look(light);
			if (!DeadLight::Freed(read)) {
				continue;
			}
			++written;
			logger::warn("portal: freed light {:X} is number {} of {} in the game's list of lights to look at again (first bytes {:X}, {} owner(s)); before: {}",
				reinterpret_cast<std::uintptr_t>(light), i + 1, data.unk190.size(), read.first, read.refCount,
				takenLights.Before(light));
		}
	}

	// F3670, logging only: a light goes into a scene's list of lights to look at again (ID 106341) while it is already dead.
	// Its count is read before the game raises it: afterwards a dead light looks like one with an owner, which is why the check
	// before the update (CheckRefreshQueue) never saw it. Under the game's own lock, so no other thread's removal falls between.
	namespace
	{
		using queue_t = void (*)(RE::ShadowSceneNode*, RE::BSLight*);
		void NoteQueued(RE::ShadowSceneNode* a_scene, const RE::BSLight* a_light, const void* a_caller, const char* a_way)
		{
			const auto read = DeadLight::Look(a_light);
			if (!DeadLight::Freed(read)) {
				return;
			}
			static std::atomic_int written = 0;
			if (written.fetch_add(1) >= 20) {
				return;
			}
			void*       frames[10]{};
			const auto  count = ::RtlCaptureStackBackTrace(2, 10, frames, nullptr);
			std::string stack;
			for (int i = 0; i < count; ++i) {
				const auto at = reinterpret_cast<std::uintptr_t>(frames[i]);
				HMODULE    module = nullptr;
				::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(at), &module);
				stack += std::format(" {}+{:X}", Hooks::ModuleOf(at), at - reinterpret_cast<std::uintptr_t>(module));
			}
			logger::warn("portal: a light that is already freed goes into the game's list of lights to look at again: {:X} (first bytes {:X}, {} owner(s)), scene {}, {}, thread {}, called from {:X}, stack{}; before: {}",
				reinterpret_cast<std::uintptr_t>(a_light), read.first, read.refCount,
				a_scene == RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0] ? "world" : "other", a_way, ::GetCurrentThreadId(),
				reinterpret_cast<std::uintptr_t>(a_caller) - REL::Module::get().base(), stack, takenLights.Before(a_light));
		}
		// By its NiLight (ID 106340 + 0x1E, a jump) and all active ones (ID 106355 + 0x5C, a call).
		template <bool One>
		struct QueueHook
		{
			static void Thunk(RE::ShadowSceneNode* a_scene, RE::BSLight* a_light)
			{
				if (!a_scene || !a_light) {
					func(a_scene, a_light);
					return;
				}
				RE::BSSpinLockGuard locker(a_scene->GetRuntimeData().lightQueueLock);
				NoteQueued(a_scene, a_light, _ReturnAddress(), One ? "one light" : "all active lights");
				func(a_scene, a_light);
			}
			static inline REL::Relocation<queue_t> func;
		};
		template <bool One>
		bool InstallQueueHook(std::uintptr_t a_site)
		{
			const auto* code = reinterpret_cast<const std::uint8_t*>(a_site);
			const auto  target = a_site + 5 + *reinterpret_cast<const std::int32_t*>(code + 1);
			// Only a log line hangs on it: a game with other code here goes on without.
			if (code[0] != (One ? 0xE9 : 0xE8) || target != REL::ID(106341).address()) {
				return false;
			}
			QueueHook<One>::func = target;
			std::atomic_thread_fence(std::memory_order_seq_cst);
			if constexpr (One) {
				SKSE::GetTrampoline().write_branch<5>(a_site, QueueHook<One>::Thunk);
			} else {
				SKSE::GetTrampoline().write_call<5>(a_site, QueueHook<One>::Thunk);
			}
			return true;
		}
	}

	// Every frame, right before the game's light update of the world scene (ID 106337 + 0x2B). The check of hold.8 stood in a hook
	// that this add-on never installs (Travel.cpp's FrameLightsHook), so it has never run before hold.11.
	struct QueueCheckHook
	{
		static void Thunk(RE::ShadowSceneNode* a_scene, void* a_arg)
		{
			if (a_scene == RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0]) {
				CheckRefreshQueue(a_scene);
			}
			func(a_scene, a_arg);
		}
		static inline REL::Relocation<void (*)(RE::ShadowSceneNode*, void*)> func;
	};

	void InstallQueueLog()
	{
		if (REL::Module::get().version() < SKSE::RUNTIME_SSE_1_7_99) {
			return;  // read in 1.7.104 only
		}
		const bool one = InstallQueueHook<true>(REL::ID(106340).address() + 0x1E);
		const bool all = InstallQueueHook<false>(REL::ID(106355).address() + 0x5C);
		const auto update = REL::ID(106337).address() + 0x2B;
		const bool check = Hooks::DirectCall(update, REL::RelocationID(99701, 106335));
		if (check) {
			Hooks::Call(SKSE::GetTrampoline(), update, QueueCheckHook::Thunk, QueueCheckHook::func);
		}
		logger::info("portal: log of dead lights in the list of lights to look at again: one light {}, all lights {}, before the update {}",
			one ? "on" : "off", all ? "on" : "off", check ? "on" : "off (another mod is there)");
	}

	int CheckPassLights(RE::ShadowSceneNode* a_scene, const char* a_where)
	{
		// Render thread only. Each freed light is written once per place (light list, render pass); after 40 lines the check is
		// over for this session.
		static std::unordered_set<std::uintptr_t> written;
		static std::size_t                        mostShapes = 0;
		static bool                               first = true, effectsSeen = false, spaced = false;
		static std::uint32_t                      skip = 0, step = 1, timed = 0;
		static double                             spent = 0.0;
		if (!a_scene || written.size() >= 40) {
			return 0;
		}
		if (skip > 0) {
			--skip;
			return 0;
		}
		const auto  started = std::chrono::steady_clock::now();
		auto&       data = a_scene->GetRuntimeData();
		int         found = 0;
		std::size_t shapes = 0, effects = 0, passes = 0;
		// The same few lights sit in nearly every shape's list: one seen alive in this call is not read again.
		std::array<const RE::BSLight*, 64> alive{};
		const auto check = [&](const RE::BSLight* a_light, const RE::BSGeometry* a_geometry, const void* a_pass, std::uint32_t a_technique, std::uint32_t a_index) {
			auto& known = alive[(reinterpret_cast<std::uintptr_t>(a_light) >> 4) % alive.size()];
			if (!a_light || known == a_light || written.size() >= 40) {
				return;
			}
			const auto light = DeadLight::Look(a_light);
			if (!DeadLight::Freed(light)) {
				known = a_light;
				return;
			}
			if (!written.insert(reinterpret_cast<std::uintptr_t>(a_light) ^ (a_pass ? 1u : 0u)).second) {
				return;
			}
			++found;
			logger::warn("portal: light check before a {}: shape '{}' {:X} has freed light {:X} in its {} (light {}, pass {:X}, technique {:X}, count {:X}, first {:X}{}){}", a_where,
				a_geometry->name.c_str() ? a_geometry->name.c_str() : "", reinterpret_cast<std::uintptr_t>(a_geometry), reinterpret_cast<std::uintptr_t>(a_light),
				a_pass ? "render pass" : "light list", a_index, reinterpret_cast<std::uintptr_t>(a_pass), a_technique, light.refCount, light.first,
				light.read ? "" : ", memory gone", written.size() == 40 ? "; the check ends here for this session" : "");
		};
		{
			RE::BSSpinLockGuard locker(data.objectListLock);
			for (auto& object : data.litGeometry) {
				auto* geometry = object ? object->AsGeometry() : nullptr;
				auto* property = geometry ? geometry->GetGeometryRuntimeData().shaderProperty.get() : nullptr;
				if (!property) {
					continue;
				}
				++shapes;
				if (netimmerse_cast<RE::BSEffectShaderProperty*>(property)) {
					++effects;
				}
				if (auto* lights = property->lightData) {
					std::uint32_t index = 0;
					for (const auto* light : lights->lights) {
						check(light, geometry, nullptr, 0, index++);
					}
				}
				// A shape has a handful of passes; 64 is where a damaged list ends.
				int      steps = 0;
				PassRead read;
				for (const auto* pass = property->renderPassList.head; pass && steps < 64; pass = read.next, ++steps) {
					ReadPass(pass, read);
					++passes;
					for (std::uint32_t i = 0; i < read.count; ++i) {
						check(read.lights[i], geometry, pass, read.technique, i);
					}
				}
			}
		}
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
		// What the check really looks at, so a log without a line above can be read: at the first view, when it doubles, and
		// at the first effect shape (the mist of report 1036 is one).
		if (first || shapes > 2 * mostShapes || (effects && !effectsSeen)) {
			first = false;
			mostShapes = std::max(mostShapes, shapes);
			effectsSeen = effectsSeen || effects;
			logger::info("portal: light check before a {}: {} lit shape(s), {} effect(s), {} pass(es), {:.3f} ms", a_where, shapes, effects, passes, ms);
		}
		// A logger must not cost frames: over 0.3 ms on average, it looks at one view in four instead of every one.
		// The step is uneven (0 to 6 views skipped): an even one would skip the same view of a fixed set for ever.
		if (spaced) {
			step = step * 1664525u + 1013904223u;
			skip = (step >> 16) % 7;
		} else {
			spent += ms;
			if (++timed == 128) {
				if (spent / timed > 0.3) {
					spaced = true;
					logger::info("portal: light check takes {:.3f} ms a view, from now on about one view in four", spent / timed);
				}
				spent = 0.0;
				timed = 0;
			}
		}
		return found;
	}

	void Clear(RE::ShadowSceneNode* a_scene)
	{
		if (!a_scene) {
			return;
		}
		// Stop publishing this private scene before removing its lights.
		// The accumulated shadow list contains raw pointers. Keep the owners
		// alive through both removal updates and the final list reset.
		if (Shown(a_scene)) Show(nullptr);
		auto& data = a_scene->GetRuntimeData();
		std::vector<RE::NiPointer<RE::BSShadowLight>> shadowOwners;
		shadowOwners.reserve(data.activeShadowLights.size());
		for (const auto& light : data.activeShadowLights) {
			if (light) shadowOwners.push_back(light);
		}
		// Attaching a cell under this scene also registers its geometry, particles and actor roots
		// here (the scene is the parent). The engine's detach cleans up the scene it thinks owns
		// the cell (the world's), so these stayed behind and the next cell's portal pass crashed on
		// the released cell's stale passes.
		{
			RE::BSSpinLockGuard locker(data.objectListLock);
			data.litGeometry.clear();
			data.particleNodes.clear();
			data.actorRootNodes.clear();
		}
		{
			// Lights queued and never taken in or out (a scene not shown has no light update): the
			// space is going, and its lights to be removed are queued again below.
			RE::BSSpinLockGuard locker(data.lightQueueLock);
			data.lightQueueAdd.clear();
			data.lightQueueRemove.clear();
			data.unk190.clear();
		}
		// RemoveAllLights only queues the lights, and not even that before the scene's first light
		// update (ID 106332 reads the byte the update sets at +0x300): they leave the scene and
		// their shapes at its next update, which a scene let go never had. Left queued, the lights
		// stayed active in a scene used again for the next space. So the update is run here, once to
		// make the scene take removals and once to carry them out, without its per-light upkeep
		// (walking the scene again for every light that moved).
		// The removal (ID 106333) leaves a light paired with the shapes it lights; only its
		// destructor undoes that (ClearGeometryList, ID 108285), when its last reference goes. Until
		// then the shapes' light data keeps a raw pointer to it, and the next cull copies it into
		// their passes: Modhold report 977 (1.7.104) crashed drawing an interior seen through a
		// window, BSEffectShader::SetupGeometry (ID 107527 + 0x4EA) reading a pass light whose
		// memory was already freed (its vtable slot the heap's link to the next 0x140 block).
		// Undone here, the shapes build their passes without it from the next cull on. The same fix
		// as Seamless Skyrim 0724cc61 (19 Dec 2026, its 0.14.1).
		ForEachLight(a_scene, [](RE::BSLight* a_light) { a_light->ClearGeometryList(); });
		const bool disabled = std::exchange(data.disableLightUpdate, true);
		UpdateLights(a_scene);
		a_scene->RemoveAllLights();
		UpdateLights(a_scene);
		data.disableLightUpdate = disabled;
		// A partial removal can leave both retained lights and stale entries
		// for removed ones. Drop the whole scratch list while the owners live.
		data.shadowLightsAccum.clear();
		if (!data.activeLights.empty() || !data.activeShadowLights.empty()) {
			logger::warn("portal: light removal incomplete, {} regular and {} shadow light(s) remain",
			    data.activeLights.size(), data.activeShadowLights.size());
		}
	}

	void Retire(RE::NiPointer<RE::ShadowSceneNode> a_scene)
	{
		if (!a_scene) {
			return;
		}
		Clear(a_scene.get());
		// A cell the release left under it (one the player is in, the engine's now): reused, the
		// next space would be drawn with it. Kept out of use instead, as every scene once was.
		const auto children = std::ranges::count_if(a_scene->GetChildren(), [](const RE::NiPointer<RE::NiAVObject>& a_child) { return a_child != nullptr; });
		const auto& data = a_scene->GetRuntimeData();
		if (children > 0 || !data.activeLights.empty() || !data.activeShadowLights.empty() || !data.shadowLightsAccum.empty()) {
			logger::warn("portal: retired scene still owns {} node(s), {} light(s), {} shadow light(s); excluded from reuse",
			    children, data.activeLights.size(), data.activeShadowLights.size());
			Pool().holding.push_back(std::move(a_scene));
			return;
		}
		Pool().retired.push_back(std::move(a_scene));
	}

	bool IsOurs(const RE::NiAVObject* a_top)
	{
		const char* name = ourName.load(std::memory_order_relaxed);
		return a_top && name && a_top->name.data() == name;
	}

	int Adopt(RE::ShadowSceneNode* a_scene, const RE::NiAVObject* a_cell3D, const std::vector<RE::NiPointer<RE::BSLight>>& a_coming)
	{
		auto* portal = a_scene;
		if (!portal || !a_cell3D) {
			return 0;
		}
		int moved = 0;
		// A street merged into an interior hangs in the world scene, where the engine registers one
		// of its lights again every frame; added to ours each time, the portal scene held it 1400
		// times after two minutes and the game crashed in the world scene's light list.
		std::unordered_set<const RE::BSLight*> ours;
		// By NiLight too: within a crossing the engine queues a second BSLight for each light of a
		// space that changed scene as it was (Take, Give). Taken in as well, each walked the scene
		// again: 42 of Belethor's, ~3 ms of walking out.
		std::unordered_set<const RE::NiLight*> lit;
		ForEachLight(portal, [&](RE::BSLight* a_light) {
			ours.insert(a_light);
			lit.insert(a_light->light.get());
		});
		{
			auto& data = portal->GetRuntimeData();
			RE::BSSpinLockGuard locker(data.lightQueueLock);
			for (auto& light : data.lightQueueAdd) {
				if (light) {
					lit.insert(light->light.get());
				}
			}
		}
		for (auto& light : a_coming) {
			lit.insert(light->light.get());
		}
		for (auto* engineScene : RE::BSShaderManager::State::GetSingleton().shadowSceneNode) {
			if (!engineScene || engineScene == portal) {
				continue;
			}
			// Collect first: RemoveLight edits the arrays being iterated.
			std::vector<RE::NiPointer<RE::BSLight>> lights;
			ForEachLight(engineScene, [&](RE::BSLight* a_light) {
				if (a_light->light && IsUnder(a_light->light.get(), a_cell3D)) {
					lights.emplace_back(a_light);
				}
			});
			for (auto& light : lights) {
				engineScene->RemoveLight(light);
				if (ours.insert(light.get()).second && lit.insert(light->light.get()).second) {
					portal->AddLight(light.get());
					++moved;
				}
			}
			// The cell the player just left gets its lights made anew on the attach (ID 19059), and
			// those wait in the scene's add queue until its next light update. Missed here, they
			// went live in the world scene for the frame of arrival: the room walked into was lit
			// by the one left behind as well (Jorrvaskr's hearth through its living quarters), the
			// whole screen flashed bright, and eye adaptation took a few frames to dim it again.
			std::vector<RE::NiPointer<RE::BSLight>> queued;
			{
				auto&               data = engineScene->GetRuntimeData();
				RE::BSSpinLockGuard locker(data.lightQueueLock);
				auto&               queue = data.lightQueueAdd;
				for (auto it = queue.begin(); it != queue.end();) {
					if (*it && (*it)->light && IsUnder((*it)->light.get(), a_cell3D)) {
						queued.push_back(*it);
						it = queue.erase(it);
					} else {
						++it;
					}
				}
			}
			for (auto& light : queued) {
				const bool kept = ours.insert(light.get()).second && lit.insert(light->light.get()).second;
				if (kept) {
					portal->AddLight(light.get());
					++moved;
				}
				NoteTaken(engineScene, light.get(), kept);
			}
			if (!queued.empty()) {
				logger::info("portal: {} light(s) taken from the engine scene's add queue", queued.size());
			}
		}
		return moved;
	}

	bool LightUnder(const RE::BSLight* a_light, const RE::NiAVObject* a_ancestor)
	{
		return a_light->light && a_ancestor && IsUnder(a_light->light.get(), a_ancestor);
	}

	std::vector<RE::NiPointer<RE::BSLight>> Take(RE::ShadowSceneNode* a_scene, const LightFilter& a_which)
	{
		std::vector<RE::NiPointer<RE::BSLight>> taken;
		auto&                                   data = a_scene->GetRuntimeData();
		RE::BSSpinLockGuard                     locker(data.lightQueueLock);
		RE::BSTArray<RE::NiPointer<RE::BSLight>> kept;
		for (auto& light : data.activeLights) {
			if (light && light.get() != data.sunLight && light.get() != data.cloudLight && a_which(light.get())) {
				taken.push_back(light);
			} else {
				kept.push_back(light);
			}
		}
		data.activeLights = std::move(kept);
		return taken;
	}

	int Give(RE::ShadowSceneNode* a_scene, std::vector<RE::NiPointer<RE::BSLight>>& a_lights, const LightFilter& a_which)
	{
		auto&               data = a_scene->GetRuntimeData();
		RE::BSSpinLockGuard locker(data.lightQueueLock);
		int                 given = 0;
		std::erase_if(a_lights, [&](const RE::NiPointer<RE::BSLight>& a_light) {
			if (!a_which(a_light.get())) {
				return false;
			}
			const auto same = [&](const RE::NiPointer<RE::BSLight>& a_other) { return a_other && a_other->light == a_light->light; };
			if (std::ranges::any_of(data.activeLights, same) || std::ranges::any_of(data.lightQueueAdd, same)) {
				return false;
			}
			data.activeLights.push_back(a_light);
			++given;
			return true;
		});
		return given;
	}

	void Dispose(std::vector<RE::NiPointer<RE::BSLight>>& a_lights)
	{
		// Through a scene's own removal (ID 106338), which takes each light out of its shapes' lists:
		// let go of as they are, the shapes would keep pointing at them. A scene with nothing else
		// in it: removed from the world's, the removal took the world's own light for the same
		// NiLight with it (35 of Whiterun's 53 street lights left).
		if (a_lights.empty()) {
			return;
		}
		auto& bin = Pool().disposal;
		if (!bin) {
			bin = Create();
		}
		{
			RE::BSSpinLockGuard locker(bin->GetRuntimeData().lightQueueLock);
			for (auto& light : a_lights) {
				bin->GetRuntimeData().activeLights.push_back(light);
			}
		}
		// Clear, not RemoveAllLights alone: that only queued them in a scene that has no update, and
		// every light let go stayed for good, with its ~200 KB culling process.
		Clear(bin.get());
		if (!bin->GetRuntimeData().activeLights.empty() || !bin->GetRuntimeData().activeShadowLights.empty()) {
			Pool().holding.push_back(std::move(bin));
		}
		a_lights.clear();
	}

	void Refresh(RE::ShadowSceneNode* a_scene, std::vector<RE::NiPointer<RE::BSLight>>& a_lights, std::size_t a_count)
	{
		auto&               data = a_scene->GetRuntimeData();
		RE::BSSpinLockGuard locker(data.lightQueueLock);
		for (std::size_t i = 0; i < a_count && !a_lights.empty(); ++i) {
			auto light = std::move(a_lights.back());
			a_lights.pop_back();
			// Only while it is still this scene's (ID 106335 + 0x1A0 walks for every light queued here).
			if (std::ranges::find(data.activeLights, light) != data.activeLights.end()) {
				data.unk190.push_back(light);
			}
		}
	}

	std::vector<RE::NiPointer<RE::BSLight>> WorldLights()
	{
		std::vector<RE::NiPointer<RE::BSLight>> lights;
		if (auto* world = RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0]) {
			ForEachLight(world, [&](RE::BSLight* a_light) { lights.emplace_back(a_light); });
		}
		return lights;
	}

	void PrepareForView()
	{
		ForEachLight(Get(), [](RE::BSLight* a_light) {
			a_light->frustrumCull = 0;  // 0 = visible, 255 = culled
			a_light->lodDimmer = 1.0f;
		});
	}

	void PrepareUnshownForView(RE::ShadowSceneNode* a_scene)
	{
		if (!a_scene || a_scene == registered) {
			return;
		}
		UpdateLights(a_scene);
		ForEachLight(a_scene, [](RE::BSLight* a_light) {
			a_light->frustrumCull = 0;
			a_light->lodDimmer = 1.0f;
		});
	}

	json Describe(RE::ShadowSceneNode* a_scene, const RE::NiAVObject* a_cell3D)
	{
		if (!a_scene) {
			return nullptr;
		}
		auto&       data = a_scene->GetRuntimeData();
		int         cellLights = 0;
		std::size_t pairs = 0;
		ForEachLight(a_scene, [&](RE::BSLight* a_light) {
			if (a_light->light && a_cell3D && IsUnder(a_light->light.get(), a_cell3D)) {
				++cellLights;
			}
			pairs += a_light->geomList.size();
		});
		return {
			{ "sceneGraphIndex", data.sceneGraphIndex },
			{ "activeLights", data.activeLights.size() },
			{ "activeShadowLights", data.activeShadowLights.size() },
			{ "queuedAdd", data.lightQueueAdd.size() },
			{ "remoteCellLights", cellLights },
			{ "lightGeometryPairs", pairs },
			{ "litGeometry", data.litGeometry.size() },
			{ "particleNodes", data.particleNodes.size() },
			{ "actorRootNodes", data.actorRootNodes.size() },
		};
	}

	json DescribeAll(const RE::NiAVObject* a_cell3D)
	{
		json engine = json::array();
		for (auto* engineScene : RE::BSShaderManager::State::GetSingleton().shadowSceneNode) {
			engine.push_back(Describe(engineScene, a_cell3D));
		}
		// Diagnostics: raw values of the world scene's lights, to compare with the same lights
		// while they sit in the portal scene.
		json worldLights = json::array();
		if (auto* world = RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0]) {
			for (auto& bsLight : world->GetRuntimeData().activeLights) {
				auto* ni = bsLight ? bsLight->light.get() : nullptr;
				if (!ni || worldLights.size() >= 40) {
					continue;
				}
				auto& d = ni->GetLightRuntimeData();
				worldLights.push_back(std::format("pos=({:.0f},{:.0f},{:.0f}) radius=({:.0f},{:.0f},{:.0f}) fade={:.2f} bits={:X}", ni->world.translate.x, ni->world.translate.y,
					ni->world.translate.z, d.radius.x, d.radius.y, d.radius.z, d.fade, std::bit_cast<std::uint32_t>(d.ambient.red)));
			}
		}
		return { { "engine", engine }, { "portal", Describe(Get(), a_cell3D) }, { "retired", Pool().retired.size() }, { "holding", Pool().holding.size() }, { "worldLights", worldLights } };
	}
}
