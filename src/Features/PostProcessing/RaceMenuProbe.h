#pragma once

struct PostProcessing;

/**
 * @brief Hold Shaders (card F2216): one snapshot to HoldShaders.log each time the RaceSex Menu opens.
 *
 * Writes the depth of field focus node (name, parent chain, world position against the head bones), the focus
 * point and distance, whether autofocus resolved, the auto exposure values and a one-off NaN/Inf count of the HDR
 * frame. Started by the menu's open event; the snapshot is taken once, a fixed number of drawn frames after the
 * open (so the fade-in is over), and nothing runs while the menu is closed. Logging only: it changes nothing.
 */
namespace RaceMenuProbe
{
	/** @brief Registers the menu open/close sink. Called once at DataLoaded. */
	void Register();

	/** @brief Called once per scene frame from PostProcessing::PreProcess with the HDR scene target. */
	void OnSceneFrame(PostProcessing& a_postProcessing, ID3D11Texture2D* a_hdr, ID3D11ShaderResourceView* a_hdrSRV);
}
