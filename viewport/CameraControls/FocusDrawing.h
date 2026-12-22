#pragma once

// How the viewport shows a camera's focus: the focus plane (the comp's frame
// at the Focus Distance), and with depth of field on the near and far ends
// of the estimated sharp range. A viewport aid: nothing here is rendered by
// After Effects (docs/focus.md).

#include "Camera/Focus.h"
#include "Scene/SceneDrawing.h"

namespace spatialae::viewport {

inline constexpr Rgba kFocusColor{0.98f, 0.36f, 0.62f, 1.0f};
inline constexpr Rgba kFocusRangeColor{0.98f, 0.36f, 0.62f, 0.55f};
// Depth of field off: After Effects renders every depth sharp.
inline constexpr Rgba kFocusOffColor{0.62f, 0.52f, 0.57f, 0.8f};

// Adds the plane's outline, centre mark and axis line to `lines` and its area
// to `fills` (triangles). `depthOfField` off: the plane alone, dimmed.
void drawFocus(VertexList &lines, VertexList &fills, const camera::RigPose &camera, const math::CompFrame &frame,
               const camera::FocusLens &lens, bool depthOfField);

} // namespace spatialae::viewport
