#include "SceneBridge.h"

#include "Options.h"
#include "Planting.h"

#include <atomic>
#include <excpt.h>

namespace FoS::scenes
{
	namespace
	{
		constexpr std::uint32_t kInterfaceExchangeMessage = 0x4f5354;

		void* g_interfaceMap = nullptr;
		bool  g_connected = false;

		void* const kFaulted = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));

		void* GuardedCall(void* a_object, std::size_t a_slot, void* a_argument)
		{
			__try {
				auto vtable = *reinterpret_cast<std::uintptr_t**>(a_object);
				using Fn = void* (*)(void*, void*);
				return reinterpret_cast<Fn>(vtable[a_slot])(a_object, a_argument);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return kFaulted;
			}
		}

		void* GuardedCall0(void* a_object, std::size_t a_slot)
		{
			__try {
				auto vtable = *reinterpret_cast<std::uintptr_t**>(a_object);
				using Fn = void* (*)(void*);
				return reinterpret_cast<Fn>(vtable[a_slot])(a_object);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return kFaulted;
			}
		}

		void WarnAbiOnce(const char* a_where)
		{
			static std::atomic<bool> warned{ false };
			if (!warned.exchange(true)) {
				logger::warn("OStim call faulted at {} (ABI mismatch?). Scene integration inert.", a_where);
			}
		}

		class ThreadEventSink
		{
		public:
			virtual void OnThread(void* a_thread) = 0;
		};

		class ThreadActorSink
		{
		public:
			virtual bool OnActor(void* a_threadActor) = 0;
		};

		class SceneListener :
			public ThreadEventSink,
			public ThreadActorSink
		{
		public:
			explicit constexpr SceneListener(bool a_hold) noexcept :
				_hold(a_hold)
			{}

			void OnThread(void* a_thread) override
			{
				const auto& opts = Options::GetSingleton()->Get();
				if (!a_thread || !opts.enabled || !opts.ostimIntegration) {
					return;
				}
				_touched = 0;
				if (GuardedCall(a_thread, 4, static_cast<ThreadActorSink*>(this)) == kFaulted) {
					WarnAbiOnce("Thread::forEachThreadActor");
					return;
				}
				logger::info("[scenes] OStim scene {}: foot IK {} for {} actor(s).",
					_hold ? "started" : "ended", _hold ? "paused" : "resumed", _touched);
			}

			bool OnActor(void* a_threadActor) override
			{
				if (!a_threadActor) {
					return true;
				}
				auto* result = GuardedCall0(a_threadActor, 0);
				if (result == kFaulted) {
					WarnAbiOnce("ThreadActor::getGameActor");
					return true;
				}
				if (auto* actor = static_cast<RE::Actor*>(result)) {
					planting::SetSceneHold(actor, _hold);
					++_touched;
				}
				return true;
			}

		private:
			bool _hold;
			int  _touched = 0;
		};

		SceneListener g_sceneStart{ true };
		SceneListener g_sceneEnd{ false };
	}

	bool ConnectOStim()
	{
		if (g_connected) {
			return true;
		}
		auto* messaging = SKSE::GetMessagingInterface();
		if (!messaging) {
			return false;
		}

		if (!::GetModuleHandleW(L"OStim.dll")) {
			logger::info("OStim.dll is not loaded in this session; scene integration off.");
			return false;
		}

		g_interfaceMap = nullptr;
		messaging->Dispatch(kInterfaceExchangeMessage, &g_interfaceMap, sizeof(g_interfaceMap), "OStim");

		if (!g_interfaceMap) {
			logger::info("OStim.dll is loaded but didn't answer the interface exchange (message {:#x}); scene integration off.",
				kInterfaceExchangeMessage);
			return false;
		}

		auto* threads = GuardedCall(g_interfaceMap, 0, const_cast<char*>("Threads"));
		if (!threads || threads == kFaulted) {
			logger::info("OStim answered the exchange but has no 'Threads' interface; scene integration off.");
			return false;
		}

		auto* abi = GuardedCall0(threads, 1);
		const auto abiVersion = (abi == kFaulted) ? 0 : static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(abi));

		if (GuardedCall(threads, 3, static_cast<ThreadEventSink*>(&g_sceneStart)) == kFaulted ||
			GuardedCall(threads, 7, static_cast<ThreadEventSink*>(&g_sceneEnd)) == kFaulted) {
			WarnAbiOnce("ThreadInterface::registerListener");
			return false;
		}

		g_connected = true;
		logger::info("Connected to OStim (Threads interface v{}); scene start/end will pause and resume foot IK.", abiVersion);
		return true;
	}
}
