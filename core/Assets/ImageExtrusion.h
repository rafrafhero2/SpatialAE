#pragma once

// An image made into an extruded 3D object (docs/image-to-3d.md): its
// settings, how a layer remembers them, and the solid the viewport shows.
//
// SpatialAe holds it as a layer of its own (a native null) tagged with the
// settings; the shapes are traced from the file again whenever needed. The
// commit makes it an After Effects shape layer (sync/AeEdits "createLayer",
// kind "extrusion"); that layer keeps the tag, so the preview goes on.

#include "Assets/ImageTrace.h"

#include <QtCore/QString>
#include <QtCore/QStringList>

#include <optional>
#include <vector>

namespace spatialae::assets {

inline constexpr const char *kExtrusionTag = "spatialae:image3d=";

// What one commit can send; a photograph traces to far more.
inline constexpr int kExtrusionMaxLoops = 400;
inline constexpr int kExtrusionMaxPoints = 12000;

struct ExtrusionSettings
{
    QString image;            // the file
    qint64 sourceLayer = 0;   // the After Effects layer it was made from (0: a dropped file)
    double depth = 30.0;      // 5-150 px
    double bevel = 2.0;       // 0-10 px
    double simplify = 1.2;    // 0.2-4 px
    bool detectLines = true;  // dark lines as their own shapes
    bool stroke = false;      // an extra black stroke
    double strokeWidth = 4.0; // 1-20 px
    double spin = 0.0;        // degrees per second around Y
    bool operator==(const ExtrusionSettings &) const = default;

    [[nodiscard]] TraceOptions traceOptions() const { return {simplify, detectLines, kTraceDarkThreshold}; }
};

// Every number finite and in its range.
void clampExtrusion(ExtrusionSettings &s);

QString extrusionTag(const ExtrusionSettings &s);
std::optional<ExtrusionSettings> extrusionFromTags(const QStringList &flags);
// `flags` with its extrusion tag replaced.
QStringList withExtrusionTag(QStringList tags, const ExtrusionSettings &s);

// Files an image can be made from.
[[nodiscard]] bool isTraceableImage(const QString &path);
QString imageFileFilter();

// Why a trace cannot become an After Effects layer, or empty.
QString whyNotExtrudable(const ImageTrace &trace);

// --- The solid ------------------------------------------------------------------
// Triangles in the layer's own space as After Effects has it (+Y down, +Z
// away from the viewer), z from 0 to the depth; the viewport converts.

struct SolidVertex
{
    float x, y, z;
    float nx, ny, nz;
};
struct SolidMesh
{
    std::vector<SolidVertex> vertices;
    std::vector<uint32_t> indices;
    [[nodiscard]] bool isEmpty() const { return indices.empty(); }
};

struct ExtrusionSolid
{
    SolidMesh fill, lines, stroke;
};
// The bevel is an angular one: the caps drawn in by the bevel depth and
// joined to the sides by a 45 degree slope. Close to After Effects' own, not
// the same code: thin parts narrower than twice the bevel can differ.
ExtrusionSolid extrudeTrace(const ImageTrace &trace, const ExtrusionSettings &s);

// The area inside the loops by the even-odd rule, as triangles (three points
// each). Loops may touch, nest and cross.
std::vector<TracePoint> triangulateEvenOdd(const QList<TraceLoop> &loops);

} // namespace spatialae::assets
