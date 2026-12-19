#pragma once

// The viewport's navigation camera: an orbit rig around a pivot.
//
// This is the *viewport* camera only. It is not a scene object, not a RAF
// camera rig and never an After Effects camera: moving it changes nothing in
// the scene or in AE. "Look through" copies a scene camera's pose into it;
// navigating afterwards moves only the view.
//
// RAF world conventions (docs/coordinate-systems.md): +Y up, the camera
// looks down its local -Z.

#include "Math/Quat.h"
#include "Math/Vec3.h"
#include "Scene/SceneData.h"

#include <optional>

namespace raf3d::viewport {

struct ViewPose
{
    math::Vec3 position;
    math::Quat rotation;            // camera local -> world
    double verticalFovDegrees = 30; // across the viewport height
};

class OrbitView
{
public:
    // AE's default comp view: looking down -Z at the comp centre from the
    // comp's default camera distance (`zoom`), with the comp filling the
    // viewport like AE's Active Camera view does.
    void resetToComp(const scene::SceneSettings &settings, double zoom, double viewportAspect);

    // Mouse deltas in pixels. Orbit: yaw about world +Y, pitch about the
    // view's own X axis; roll from a look-through pose is kept.
    void orbit(double dxPixels, double dyPixels);
    // Moves the pivot in the view plane so the point under the cursor
    // follows it (at the pivot's depth).
    void pan(double dxPixels, double dyPixels, double viewportHeightPixels);
    // Positive steps move towards the pivot (each step 15 % closer).
    void dolly(double steps);
    // Frames a world-space box, keeping the view direction.
    void frame(const math::Vec3 &min, const math::Vec3 &max, double viewportAspect);
    // Takes a pose (look through a scene camera). The pivot is placed
    // `pivotDistance` in front of it.
    void setPose(const ViewPose &pose, double pivotDistance);
    void setVerticalFov(double degrees);

    [[nodiscard]] ViewPose pose() const;
    [[nodiscard]] const math::Vec3 &pivot() const { return m_pivot; }
    [[nodiscard]] double distance() const { return m_distance; }
    [[nodiscard]] const math::Quat &rotation() const { return m_rotation; }

    static constexpr double kMinDistance = 1.0;
    static constexpr double kMaxDistance = 1e6;
    static constexpr double kOrbitDegreesPerPixel = 0.3;

private:
    math::Vec3 m_pivot;
    math::Quat m_rotation = math::Quat::identity();
    double m_distance = 2666.67;
    double m_verticalFov = 39.6;
};

// A scene camera's pose for "look through": position and orientation from
// its world matrix (scale and shear from parents removed: AE cameras render
// with an orthonormal view), and the vertical field of view of its zoom for
// a viewport of `viewportAspect` showing the comp's frame. Empty when the
// object is not a camera or its matrix is unusable.
std::optional<ViewPose> cameraViewPose(const scene::SceneData &scene, scene::ObjectId camera, double viewportAspect);

// Vertical field of view that shows the comp frame seen at `zoom` inside a
// viewport of `viewportAspect` (letterboxed when the shapes differ).
double fitVerticalFovDegrees(const scene::SceneSettings &settings, double zoom, double viewportAspect);

} // namespace raf3d::viewport
