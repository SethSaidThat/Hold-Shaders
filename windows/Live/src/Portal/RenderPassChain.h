#pragma once

#include <unordered_set>

namespace Portal
{
	// RenderBatches follows passGroupNext *after* the draw hook returns. The
	// same pass may legitimately start a new batch, including another cascade.
	template <class Pass>
	class RenderPassChain
	{
	public:
		bool CutLoop(Pass& a_pass)
		{
			auto* next = a_pass.passGroupNext;
			if (!next) {
				expected = nullptr;
				return false;
			}
			if (expected != &a_pass) {
				visited.clear();
			}
			visited.insert(&a_pass);
			if (visited.contains(next)) {
				// Preserve the whole valid prefix. Never dereference a stale
				// successor or walk ahead of the engine to search for a cycle.
				a_pass.passGroupNext = nullptr;
				expected = nullptr;
				return true;
			}
			expected = next;
			return false;
		}

	private:
		const Pass*                     expected{};
		std::unordered_set<const Pass*> visited;
	};
}
