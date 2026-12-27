#pragma once

#include "Assets/ModelScale.h"
#include "Math/AeCoordinates.h"
#include "Math/Vec3.h"

#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <QtCore/QStringList>

namespace spatialae::scene {

enum class ObjectType {
    Null,   // transform-only object (AE null layer, grouping)
    Layer,  // planar AE 3D layer (solid, footage, precomp, text, shape)
    Model,  // 3D mesh (SpatialAe primitive or imported asset)
    Camera, // scene camera (maps to an AE camera layer)
    Light,  // scene light (maps to an AE light layer)
};

QString objectTypeName(ObjectType type);
bool objectTypeFromName(QStringView name, ObjectType *out);

// Composition-level settings the scene lives in.
struct SceneSettings
{
    QString name;
    int width = 1920;         // pixels
    int height = 1080;        // pixels
    double pixelAspect = 1.0; // pixel width / pixel height
    double frameRate = 30.0;  // frames per second
    double duration = 10.0;   // seconds
    qint64 hostCompId = 0;    // AE composition item id; 0 = not linked

    [[nodiscard]] QStringList validate() const;
    // Composition frame for AE <-> SpatialAe coordinate conversion.
    [[nodiscard]] math::CompFrame compFrame() const
    {
        return {static_cast<double>(width), static_cast<double>(height), pixelAspect};
    }
    bool operator==(const SceneSettings &) const = default;
};

// The rectangle a planar layer's content occupies, in the layer's own
// pixels (AE layer space: +Y down, origin at the source's top-left corner).
// Footage, solids and precomps start at (0, 0) with the source size; text
// and shape layers can start anywhere.
// A cached image of a layer's own pixels (its source with masks and
// effects, without its transform) for the textured viewport: a proxy
// snapshot rendered by After Effects on request (ae.renderLayerFrame), never
// live video. The image covers [left, right] x [top, bottom] in the layer's
// own pixels (AE layer space, +Y down). Empty `file`: no snapshot.
struct LayerTexture
{
    QString file;        // absolute path of the cached PNG (straight alpha)
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;
    int pixelWidth = 0;  // the image's own size
    int pixelHeight = 0;
    QString takenAt;     // ISO 8601, when After Effects rendered it
    [[nodiscard]] bool isEmpty() const { return file.isEmpty(); }
    bool operator==(const LayerTexture &) const = default;
};

struct LayerData
{
    double left = 0.0;
    double top = 0.0;
    double width = 100.0;
    double height = 100.0;
    // AE extrusion depth in pixels (Advanced 3D / Cinema 4D renderers);
    // 0 = flat. SpatialAe shows the layer flat and marks it.
    double extrusionDepth = 0.0;
    LayerTexture texture;
    bool operator==(const LayerData &) const = default;
};

struct ModelData
{
    // Built-in primitive ("#Cube", "#Sphere", ...) or an asset reference
    // ("ae-item:<id>" for an After Effects 3D model layer), or an image made
    // into a solid: its settings (assets::extrusionTag).
    QString mesh = QStringLiteral("#Cube");
    // A local model file the textured viewport loads (.glb, .gltf, .obj,
    // .fbx); empty when there is none (drawn as a box).
    QString assetPath;
    // The space it takes in the object's local space (SpatialAe axes, pixels at
    // 100 % scale); assets::modelLocalBox for a file.
    assets::ModelBox box;
    bool operator==(const ModelData &) const = default;
};

struct DepthOfField
{
    bool enabled = false;
    double focusDistance = 2666.7; // pixels
    double aperture = 25.3;        // pixels (AE camera "Aperture")
    double blurLevel = 100.0;      // percent
    bool operator==(const DepthOfField &) const = default;
};

// A scene camera, stored with After Effects camera semantics.
//
// Zoom is the AE camera Zoom in pixels: the distance from the camera at which
// a layer appears at 100% size. Field of view follows from zoom and the
// composition size; that conversion belongs to the camera math module (not
// implemented yet), not to this data type.
struct CameraData
{
    bool twoNode = true; // AE two-node camera: oriented towards pointOfInterest
    math::Vec3 pointOfInterest; // in the parent's space, like position
    double zoom = 2666.7;       // AE default "50mm" preset for a 1920-wide comp
    DepthOfField depthOfField;
    bool operator==(const CameraData &) const = default;
};

enum class LightType {
    Parallel,
    Spot,
    Point,
    Ambient,
    Environment, // AE 24+: image-based light; the environment image is a host reference
};

QString lightTypeName(LightType type);
bool lightTypeFromName(QStringView name, LightType *out);

// How a light weakens with distance (AE's Falloff: 1, 2, 3).
enum class LightFalloff {
    None,
    Smooth,
    InverseSquareClamped,
};

struct LightData
{
    LightType type = LightType::Point;
    math::Vec3 color{1.0, 1.0, 1.0}; // as in AE's colour picker, 0-1 per channel
    double intensity = 100.0;        // percent
    double coneAngle = 90.0;         // degrees, spot only
    double coneFeather = 50.0;       // percent, spot only
    bool castsShadows = false;
    double shadowDarkness = 100.0;  // percent
    double shadowDiffusion = 0.0;   // pixels
    LightFalloff falloff = LightFalloff::None;
    double falloffStart = 500.0;    // pixels, AE's Radius
    double falloffDistance = 500.0; // pixels, Smooth only
    math::Vec3 pointOfInterest; // parallel and spot; parent space
    QString environmentImage;   // environment only: the file of its source layer
    bool operator==(const LightData &) const = default;
};

enum class SyncStatus {
    Unlinked,      // exists only in SpatialAe
    Linked,        // mirrors a host (AE) layer
    Conflict,      // both sides changed since the last sync; needs a decision
    MissingInHost, // was linked, but the host layer no longer exists
};

QString syncStatusName(SyncStatus status);
bool syncStatusFromName(QStringView name, SyncStatus *out);

// Synchronization bookkeeping for one object. SceneData stores it; the sync
// layer (Milestone 3-4) decides what it means.
struct SyncInfo
{
    SyncStatus status = SyncStatus::Unlinked;
    // AE layer id (AEGP_LayerIDVal, unique within its composition); 0 = none.
    qint64 hostLayerId = 0;
    // Opaque version of the host state last seen (set by the sync layer).
    quint64 hostRevision = 0;
    // SceneObject::revision at the last successful sync. The object has
    // unsynced local edits when its revision differs.
    quint64 syncedRevision = 0;
    // Host properties SpatialAe does not model, kept verbatim so they are never
    // silently discarded (CLAUDE.md section 7, data preservation).
    QJsonObject preservedHostData;

    bool operator==(const SyncInfo &) const = default;
};

} // namespace spatialae::scene
