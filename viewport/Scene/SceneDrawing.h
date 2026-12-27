#pragma once

// What the viewport draws for a scene, as world-space vertex lists.
//
// Every vertex is computed from SceneData::worldMatrix, so what is drawn is
// exactly the scene's transform, including shear from non-uniformly scaled
// parents (which a Qt Quick 3D node hierarchy cannot represent). The renderer
// only uploads these arrays; it holds no scene state.
//
// Drawn:
//   3D layers      a quad over their content rectangle plus its outline
//   2D layers      the same, in their own color, on the comp plane (z = 0):
//                  AE composites them flat over the 3D scene, and that is
//                  where its default comp view shows them
//   nulls          three local axes
//   cameras        a frustum to a fixed fraction of the zoom distance, an up
//                  marker, and a line to the point of interest (two-node)
//   lights         a marker, spot cone or direction arrow; point of interest
//   models         a 200 px box: their size in the textured view, where the
//                  model file (if any) is fitted into it
//   parent links   child anchor to parent anchor (DrawOptions::parentLinks)
//   selected cameras  also their whole view: the comp frame at the zoom
//                  distance, where the comp appears at 100 %
// Not drawn: hidden objects (video switch off). Layer content (text glyphs,
// footage pixels) is not drawn here: the textured view (ui/Viewport) puts
// cached snapshots on textureQuad() and model files at modelPlacement().

#include "Scene/SceneData.h"

#include <QtCore/QSet>

#include <array>
#include <optional>
#include <vector>

namespace spatialae::viewport {

struct Rgba
{
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

// Interleaved x, y, z, r, g, b, a per vertex.
struct VertexList
{
    static constexpr int kFloatsPerVertex = 7;
    std::vector<float> data;

    void add(const math::Vec3 &p, const Rgba &c);
    [[nodiscard]] int vertexCount() const { return static_cast<int>(data.size() / kFloatsPerVertex); }
    [[nodiscard]] bool isEmpty() const { return data.empty(); }
    // Axis-aligned bounds; false when empty.
    bool bounds(math::Vec3 *min, math::Vec3 *max) const;
};

struct SceneDrawing
{
    VertexList lines; // line list: every two vertices form a segment
    VertexList fills; // triangle list
    VertexList links; // line list: parent links and the selected camera's view
};

struct DrawOptions
{
    QSet<scene::ObjectId> selected;
    QSet<scene::ObjectId> hidden; // generated AE rig layers hidden inside SpatialAe
    scene::ObjectId active;       // the selection's primary object, drawn brightest
    bool parentLinks = true;      // a line from each child's anchor to its parent's
    scene::ObjectId activeCamera; // drawn in its own color
    // Textured view: layers showing a snapshot get no flat fill, and models
    // whose file is shown keep their box only while selected.
    QSet<scene::ObjectId> textured;
    QSet<scene::ObjectId> shownModels;
    // Camera frustum depth as a fraction of the camera's zoom distance.
    double frustumFraction = 0.12;
};

// The shape of one object in its own SpatialAe local space (before the world
// matrix). Shared by drawing and picking so both see the same geometry.
struct ObjectShape
{
    std::vector<math::Vec3> segments; // pairs
    bool hasQuad = false;
    math::Vec3 quad[4];               // corners, counter-clockwise
    // Lines from the object to targets given in world space (point of interest).
    std::vector<math::Vec3> worldSegments;
};

// False for objects the viewport does not show (hidden).
bool isDrawn(const scene::SceneData &scene, const scene::SceneObject &object);
// Empty when the object is not drawn or its world matrix is unusable.
ObjectShape objectShape(const scene::SceneData &scene, const scene::SceneObject &object,
                        const DrawOptions &options = {});

SceneDrawing drawScene(const scene::SceneData &scene, const DrawOptions &options);

// A layer's snapshot (LayerData::texture) in world space: the corners of its
// rect at the layer's left-top, right-top, right-bottom and left-bottom (AE
// layer pixels), so image (u, v) = (0, 0), (1, 0), (1, 1), (0, 1). Nothing
// for objects without a snapshot, hidden ones, or an unusable world matrix.
std::optional<std::array<math::Vec3, 4>> textureQuad(const scene::SceneData &scene, const scene::SceneObject &object);

// Where a model is shown: its world matrix as position, rotation and scale
// (Qt Quick 3D nodes take no matrix). `exact` is false when the world
// matrix has shear (a rotated model under a non-uniformly scaled parent):
// the model is then shown at the closest position, rotation and scale.
struct ModelPlacement
{
    bool ok = false;
    bool exact = true;
    math::Vec3 position;
    math::Quat rotation;
    math::Vec3 scale{1.0, 1.0, 1.0};
};
ModelPlacement modelPlacement(const scene::SceneData &scene, const scene::SceneObject &object);
// The placement closest to a world matrix.
ModelPlacement placementOf(const math::Mat4 &world);

// The composition frame (the rectangle AE's default camera sees at z = 0)
// and a ground grid through the comp centre, in SpatialAe world space. The grid's
// centre lines are drawn in the colors of the AE axes they run along (X red,
// Z blue), with a short green line for Y.
VertexList drawCompFrame(const scene::SceneSettings &settings);
VertexList drawGrid(const scene::SceneSettings &settings, double spacing = 100.0, int halfCount = 20);

} // namespace spatialae::viewport
