#pragma once

#include "Math/Quat.h"
#include "Math/Vec3.h"

#include <QtCore/QString>

namespace spatialae::math {

// Euler angle orders.
//
// The name lists the factors of the rotation matrix from left to right:
// `XYZ` means R = Rx(x) * Ry(y) * Rz(z). With column vectors this applies Z
// first, then Y, then X about the fixed parent axes (equivalently: X, then Y,
// then Z about the rotating local axes).
//
// After Effects uses XYZ for both Orientation and X/Y/Z Rotation (measured in
// AE 26.3, see docs/coordinate-systems.md).
enum class EulerOrder {
    XYZ,
    XZY,
    YXZ,
    YZX,
    ZXY,
    ZYX,
};

QString eulerOrderName(EulerOrder order);

// Angles are in degrees, stored per axis (x, y, z) regardless of order.
Quat quatFromEulerDegrees(const Vec3 &degrees, EulerOrder order);

// Angles reproducing `rotation` in `order`, in degrees.
//
// Euler angles are not unique: there are two solutions per rotation (plus
// multiples of 360 degrees), and infinitely many at gimbal lock (middle angle
// +-90 degrees). The result is the solution closest to `reference` (component
// differences after choosing the best 360-degree offsets), which keeps
// animation continuous when converting frame by frame. At gimbal lock the
// first-applied angle keeps its reference value.
Vec3 eulerDegreesFromQuat(const Quat &rotation, EulerOrder order, const Vec3 &reference = {});

// Wraps each component into [0, 360), the range After Effects uses for Orientation.
Vec3 wrapDegrees360(const Vec3 &degrees);

} // namespace spatialae::math
