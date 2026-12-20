#include "Diagnostics.h"

#include "EngineLayout.h"
#include "Util.h"

#include <excpt.h>
#include <string>

namespace FoS::diag
{
	namespace
	{
		constexpr int kDumpLegs = 2;
		constexpr int kDumpFloats = 24;

		struct WalkReport
		{
			int           status = 0;
			int           legCount = 0;
			std::uint64_t driverInfo = 0;
			std::uint64_t legData = 0;
			float         toes[rig::kMaxLegs][3] = {};
			float         raw[kDumpLegs][kDumpFloats] = {};
		};

		int WalkLegBlock(std::uint64_t a_graph, WalkReport* a_out)
		{
			__try {
				const std::uint64_t setup = *reinterpret_cast<std::uint64_t*>(a_graph + layout::kGraphSetup);
				if (!setup) {
					return a_out->status = 0;
				}
				const std::uint64_t charData = *reinterpret_cast<std::uint64_t*>(setup + layout::kSetupCharData);
				if (!charData) {
					return a_out->status = 0;
				}
				const std::uint64_t info = *reinterpret_cast<std::uint64_t*>(charData + layout::kCharDataDriverInfo);
				if (!info) {
					return a_out->status = 0;
				}
				a_out->driverInfo = info;
				a_out->legCount   = *reinterpret_cast<std::int32_t*>(info + layout::kInfoLegCount);
				a_out->legData    = *reinterpret_cast<std::uint64_t*>(info + layout::kInfoLegData);
				if (a_out->legCount < 0 || a_out->legCount > rig::kMaxLegs || !a_out->legData) {
					return a_out->status = -1;
				}
				for (int i = 0; i < a_out->legCount; ++i) {
					const auto* toe = reinterpret_cast<const float*>(
						a_out->legData + static_cast<std::uint64_t>(i) * layout::kLegStride + layout::kLegToeTarget);
					a_out->toes[i][0] = toe[0];
					a_out->toes[i][1] = toe[1];
					a_out->toes[i][2] = toe[2];
				}
				const int full = a_out->legCount < kDumpLegs ? a_out->legCount : kDumpLegs;
				for (int i = 0; i < full; ++i) {
					const auto* leg = reinterpret_cast<const float*>(
						a_out->legData + static_cast<std::uint64_t>(i) * layout::kLegStride);
					for (int k = 0; k < kDumpFloats; ++k) {
						a_out->raw[i][k] = leg[k];
					}
				}
				return a_out->status = 1;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return a_out->status = -2;
			}
		}
	}

	int ReadLegs(RE::Actor* a_actor, rig::LegSlot (&a_out)[rig::kMaxLegs])
	{
		if (!a_actor) {
			return 0;
		}
		auto graph = rig::ActiveGraph(a_actor);
		if (!graph) {
			return 0;
		}
		const rig::RigView view = rig::GetView(graph.get());
		if (view.access != rig::Access::kOk) {
			return 0;
		}
		for (int i = 0; i < view.legCount; ++i) {
			a_out[i] = view.legs[i];
		}
		return view.legCount;
	}

	void DumpLegTable(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return;
		}
		const char* who = util::ActorLabel(a_actor);

		auto graph = rig::ActiveGraph(a_actor);
		if (!graph) {
			logger::info("[inspect] {}: no active animation graph", who);
			return;
		}
		std::string project = rig::ProjectName(graph.get());
		if (project.empty()) {
			project = "<none>";
		}

		WalkReport report{};
		WalkLegBlock(reinterpret_cast<std::uint64_t>(graph.get()), &report);
		switch (report.status) {
		case -2:
			logger::info("[inspect] {}: fault while walking the leg block -> offsets wrong for this runtime (project={})", who, project);
			return;
		case -1:
			logger::info("[inspect] {}: leg count {} at info {:#x} is implausible (offsets likely wrong, project={})", who, report.legCount, report.driverInfo, project);
			return;
		case 0:
			logger::info("[inspect] {}: null pointer in the walk (foot IK not set up yet? project={})", who, project);
			return;
		default:
			break;
		}
		logger::info("[inspect] {}: project='{}' info={:#x} legData={:#x} legs={}", who, project, report.driverInfo, report.legData, report.legCount);
		const int full = report.legCount < kDumpLegs ? report.legCount : kDumpLegs;
		for (int i = 0; i < full; ++i) {
			logger::info("[inspect]  leg[{}] raw floats over 0x60 bytes:", i);
			for (int k = 0; k < kDumpFloats; k += 4) {
				logger::info("[inspect]    +0x{:02x}: {: .3f}  {: .3f}  {: .3f}  {: .3f}",
					k * 4, report.raw[i][k], report.raw[i][k + 1], report.raw[i][k + 2], report.raw[i][k + 3]);
			}
		}
	}
}
