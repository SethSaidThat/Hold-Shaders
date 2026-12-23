#pragma once

#include "Render/Native.h"

struct ID3D11RenderTargetView;

namespace Render::Native
{
	// Forward-lit doors have no separate world shadow mask. Resolve the
	// private sun cascades against the portal depth after the colour pass.
	void ApplyPortalSun(const PortalShadowInputs& a_in, ID3D11RenderTargetView* a_color, const RE::NiPoint3& a_towardSun, float a_share);
}
