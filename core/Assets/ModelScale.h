#pragma once

// How big a 3D model file is in a scene, and where its origin goes: the one
// place that converts model file units to pixels
// (docs/coordinate-systems.md, "3D model files").
// Qt Core only.

#include "Math/Vec3.h"

#include <QtCore/QString>

#include <optional>

namespace spatialae::assets {

// After Effects shows a glTF model at 512 px per glTF unit when its layer's
// Scale is 100 % and the Object Scale of its Model Settings is 1, with the
// file's own origin at the layer's Position. The factor lies under the
// Scale property and is not part of it. Measured from the model bounds After
// Effects saved in two projects (docs/coordinate-systems.md).
inline constexpr double kAePixelsPerGltfUnit = 512.0;

// OBJ and FBX files: how After Effects sizes them has not been measured, so
// they are fitted into a cube of this size, centred on the layer. Also the
// box of a model whose size is not known.
inline constexpr double kUnmeasuredModelSize = 200.0;

struct ModelBox
{
    math::Vec3 min{-0.5 * kUnmeasuredModelSize, -0.5 * kUnmeasuredModelSize, -0.5 * kUnmeasuredModelSize};
    math::Vec3 max{0.5 * kUnmeasuredModelSize, 0.5 * kUnmeasuredModelSize, 0.5 * kUnmeasuredModelSize};
    [[nodiscard]] math::Vec3 size() const { return max - min; }
    [[nodiscard]] bool isValid() const;
    bool operator==(const ModelBox &) const = default;
};

// file point -> the object's local space (SpatialAe axes, pixels at 100 %):
// p * scale + offset. glTF's axes (+Y up, +Z towards the viewer) are SpatialAe's.
struct ModelFit
{
    double scale = 1.0;
    math::Vec3 offset;
    [[nodiscard]] ModelBox apply(const ModelBox &file) const;
    bool operator==(const ModelFit &) const = default;
};

[[nodiscard]] bool isGltfFile(const QString &path);

// The fit of a file whose content has these bounds, in the file's units.
[[nodiscard]] ModelFit modelFit(const QString &path, const ModelBox &fileBounds);

// The bounds of a .glb / .gltf file's default scene in glTF units, node
// transforms included (skins and animations are not), read from its JSON
// alone. Empty for other formats and unreadable files, with the reason.
[[nodiscard]] std::optional<ModelBox> readGltfBounds(const QString &path, QString *error = nullptr);

// The box a model file takes in its object's local space; the default box
// when its size is not known. Remembered until the file changes.
[[nodiscard]] ModelBox modelLocalBox(const QString &path);

} // namespace spatialae::assets
