#pragma once

// Local 3D model files shown in the textured viewport (docs/textured-view.md).
//
// A model file is converted once by Qt's asset tool (balsam) in a separate
// process into Qt Quick 3D's runtime form (a QML component, .mesh files and
// textures) under a cache folder named after the file's identity, so
// loading never parses the source file on RAF 3D's UI or render thread.
// Qt Core only: the conversion itself is run by the UI layer.

#include <QtCore/QString>
#include <QtCore/QStringList>

namespace raf3d::assets {

// Tag on a RAF 3D layer that shows a model file: "raf:model=<absolute path>"
// (a native null; docs/decisions/0002). Such layers stay in RAF 3D: the
// commit does not send them to After Effects.
inline constexpr const char *kModelTag = "raf:model=";

// Lower-case extensions RAF 3D loads: glb, gltf, obj, fbx.
QStringList supportedModelExtensions();
// File dialog filter for them.
QString modelFileFilter();
[[nodiscard]] bool isSupportedModelFile(const QString &path);

// The model file a layer's flags name (kModelTag), or empty.
QString modelPathFromTags(const QStringList &flags);

// Folder name for a model file's converted form: changes when the file's
// path, size or modification time changes. Empty when the file is missing.
QString modelCacheKey(const QString &path);

} // namespace raf3d::assets
