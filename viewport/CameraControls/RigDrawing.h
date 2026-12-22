#pragma once

// How the viewport shows a SpatialAe camera rig: drawn in its own color, so it
// is never mistaken for an After Effects camera.
//
//   a frustum to a fixed fraction of the zoom distance (as AE cameras are
//   drawn, SceneDrawing), an up marker, a small box at the camera,
//   a cross at the target and a line to it when the rig aims at it (dashed
//   look: drawn as short segments), or a plain line to it otherwise.

#include "Camera/CameraRig.h"
#include "Math/AeCoordinates.h"
#include "Scene/SceneDrawing.h"

namespace spatialae::viewport {

inline constexpr Rgba kRigColor{0.27f, 0.82f, 0.74f, 1.0f};
inline constexpr Rgba kRigTargetColor{0.55f, 0.92f, 0.86f, 1.0f};
// A target on a layer the comp does not have.
inline constexpr Rgba kRigMissingTargetColor{0.95f, 0.55f, 0.25f, 1.0f};

// Camera paths (camera::CameraPath): the path, its points and handles.
inline constexpr Rgba kPathColor{0.98f, 0.72f, 0.28f, 1.0f};
inline constexpr Rgba kPathDimColor{0.98f, 0.72f, 0.28f, 0.45f};
inline constexpr Rgba kPathHandleColor{0.98f, 0.88f, 0.62f, 1.0f};
inline constexpr Rgba kPathTargetColor{0.98f, 0.55f, 0.40f, 0.8f};

void drawCameraRig(VertexList &lines, const camera::RigPose &pose, const math::CompFrame &frame, bool targetFound,
                   double frustumFraction = 0.12, const Rgba &color = kRigColor,
                   const Rgba &targetColor = kRigTargetColor);

} // namespace spatialae::viewport
