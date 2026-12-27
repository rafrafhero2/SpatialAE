#pragma once

// The traced shapes of image files, kept until the file or the settings
// change. The core cannot decode images: the UI layer gives it a loader
// (setImageLoader) that returns the reduced pixels. Used on the UI thread.

#include "Assets/ImageExtrusion.h"
#include "Assets/ModelScale.h"

#include <functional>
#include <memory>

namespace spatialae::assets {

// The file's pixels reduced for tracing (reduceForTrace); invalid and why
// when it cannot be read.
using ImageLoader = std::function<TraceImage(const QString &path, QString *error)>;
void setImageLoader(ImageLoader loader);

struct TracedImage
{
    std::shared_ptr<const ImageTrace> trace; // null: could not be read
    QString error;
};
TracedImage tracedImage(const ExtrusionSettings &s);

// The space the solid takes in its object's local space (SpatialAe axes).
// `centred`: SpatialAe's own layer turns around its middle; an After Effects
// shape layer starts at its plane and has its anchor in the middle.
ModelBox extrusionBox(const ExtrusionSettings &s, bool centred);

} // namespace spatialae::assets
