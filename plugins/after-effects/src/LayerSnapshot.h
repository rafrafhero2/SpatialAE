#pragma once

#include "BridgeCommon.h"
#include "Json.h"

namespace spatialae::bridge {

// ae.renderLayerFrame (docs/ipc-protocol.md): renders one layer's own
// pixels (its source with masks and effects, in layer space, without its
// transform) to a temporary PNG for SpatialAe's textured viewport. Read-only:
// the project is not changed.
//
// params: {"compId": item id (> 0), "layerId": AE layer id,
//          "maxSize": longest side in pixels (64-2048, default 1024),
//          "time": [value, scale] comp time (optional; default the comp's
//                  current time)}
// result: {"path": UTF-8 file path of the PNG (straight alpha),
//          "width", "height": its size,
//          "downsample": AE's downsample factor (1 = full size),
//          "rect": [left, top, right, bottom] in layer pixels the image is
//                  assumed to cover (origin at the layer's top-left),
//          "sourceWidth", "sourceHeight": the size the factor came from,
//          "renderedRegion": [l, t, r, b] AE reports, in image pixels,
//          "renderMs"}
//
// Uses AEGP_RenderAndCheckoutLayerFrame (synchronous) on the main thread:
// the AEGP has no other thread for SDK calls, and the async variant's
// callback thread is not documented. One layer per request, downsampled in
// AE itself, so each call is short; SpatialAe sends them one at a time, only
// when the user asks (Refresh Textures). Main thread only. Throws
// ParamsError, NotFound, Rejected or HostFailure.
ipc::Json renderLayerFrame(const ipc::Json &params);

// Deletes snapshot files left by earlier sessions (%TEMP%\SpatialAe\snapshots).
void cleanSnapshots();

} // namespace spatialae::bridge
