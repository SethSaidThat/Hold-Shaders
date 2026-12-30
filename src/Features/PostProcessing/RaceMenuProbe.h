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

	/** @brief hold.34 (F3642): a new game began (true) or a save is loaded instead (false); two of a new game's first frames are counted at every stage, once. */
	void OnNewGame(bool a_started);

	/**
	 * @brief hold.34 (F3642): counts the scene colour at one stage of the frame that is being logged; nothing otherwise.
	 *
	 * One player's character creation was fully black after upscaling while its depth was right. The same count before the
	 * effects, before and after upscaling tells an unlit scene, a NaN that goes into the upscaler and the upscaler apart.
	 * @param a_first true at the frame's first stage: decides whether this frame is logged.
	 * @param a_renderSize true while the scene only fills the render size, not the whole texture.
	 */
	void OnStage(const char* a_stage, bool a_first, bool a_renderSize);
}
