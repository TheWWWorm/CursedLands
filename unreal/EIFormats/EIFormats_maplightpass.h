#pragma once

// AUD-310a5e4: the share of an authored LIGHT record's engine light under the raster daylight. The land on the raster
// channel takes the map lights through its own pass (LAND_RASTER_HLSL's selection), and the engine copy then carries
// only the selected light's share for the figures. Where the land stays on channel 0 (the mobile renderer below SM5,
// a scene override, the land light table) the engine light is the only one, at full strength: before, the phone
// scaled it by the empty pass list and every authored light went dark. The original registers each LIGHT record as a
// world light, and Godot keeps a local light outside its packed set.
namespace ei::maplightpass {
// `share`: the light's share in the pass, or nullptr when the pass did not select it.
inline float factor(bool dayShare, bool rasterLand, bool landTable, const float* share) {
	if (!dayShare || !rasterLand || landTable) return 1.0f;
	return share ? *share : 0.0f;
}
}  // namespace ei::maplightpass
