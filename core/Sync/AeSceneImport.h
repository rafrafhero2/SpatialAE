#pragma once

#include "Math/AeCoordinates.h"
#include "Scene/SceneData.h"
#include "Sync/AeCompSnapshot.h"

#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QString>

namespace spatialae::sync {

struct AeImportIssue
{
    enum class Severity { Info, Warning };
    Severity severity = Severity::Info;
    qint64 layerId = 0; // 0: about the comp or the whole read
    QString message;
};

// SpatialAe's world matrix of an object compared with After Effects' own
// layer-to-comp matrix (AEGP_GetLayerToWorldXform) at the read time.
struct AeMatrixCheck
{
    bool checked = false;  // AE sent a matrix
    bool matches = false;  // within tolerance
    double positionError = 0.0; // largest translation difference, square pixels
    double axisError = 0.0;     // largest difference of the scaled axes, relative
    QString likelyCause;   // when it does not match and the reason is known
};

// What importAeComp built.
struct AeImportResult
{
    scene::SceneData scene;
    QHash<qint64, scene::ObjectId> objectForLayer; // AE layer id -> object
    QHash<scene::ObjectId, AeMatrixCheck> matrixChecks;
    QList<AeImportIssue> issues;
    // The camera AE renders through at the read time, by AE's rule: the
    // topmost camera layer that is switched on and spans the current time.
    // Invalid when there is none (AE then uses its default comp camera).
    scene::ObjectId activeCamera;
    double sampleTime = 0.0; // comp seconds every value was read at
    int matricesChecked = 0;
    int matricesMismatched = 0;
    QString error; // the import failed; `scene` is empty

    [[nodiscard]] bool ok() const { return error.isEmpty(); }
};

// Positions within this many square pixels, and axes within this fraction
// of their length, count as matching AE.
inline constexpr double kMatrixPositionTolerance = 0.01;
inline constexpr double kMatrixAxisTolerance = 1e-5;

// Builds a scene from an After Effects comp.
//
// - One object per layer, in AE order, children under their AE parent.
// - Transforms: math::aeTransformToSpatial from the AE values (post-expression,
//   at the comp's current time). 2D layers use their 2D values (Z ignored).
// - Every object is linked (SyncInfo::hostLayerId = AE layer id) and keeps
//   its complete AE layer record in SyncInfo::preservedHostData, so nothing
//   AE reported is discarded, including what SpatialAe does not model.
// - Animation is not imported: keyframed and expression-driven properties
//   contribute only their current value, and are reported as such.
// - Each object is checked against AE's own world matrix.
AeImportResult importAeComp(const AeCompSnapshot &snapshot);

// The transform values the import builds a layer's transform from: the AE
// values, with cameras and lights given no anchor or scale (their Anchor
// Point is the Point of Interest) and 2D layers flattened (no Z, only Z
// rotation).
math::AeTransformValues aeLayerTransformValues(const AeLayer &layer);

// Whether After Effects turns the layer towards its point of interest
// (two-node cameras, aimed spot and parallel lights).
bool aeAimsAtPointOfInterest(const AeLayer &layer);

} // namespace spatialae::sync
