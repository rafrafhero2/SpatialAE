#pragma once

#include "Scene/SceneData.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace raf3d::scene {

// Reads and writes SceneData as JSON (format "raf3d.scene", see
// docs/scene-data.md for the schema).
//
// Loading is all-or-nothing: the document is parsed into a separate scene,
// every value and the whole hierarchy are validated, and only then is the
// target replaced. On any error the target scene is left untouched and
// `error` explains what was wrong, with the JSON path.
class SceneSerializer
{
public:
    // 2: channel "kind" (replaces "spatial"), static "value", expression
    //    "error" and "hostSamples". Version 1 files still load.
    static constexpr int kFormatVersion = 2;

    static QJsonObject toJson(const SceneData &scene);
    static QByteArray toBytes(const SceneData &scene); // indented UTF-8 JSON

    static bool fromJson(const QJsonObject &json, SceneData *target, QString *error = nullptr);
    static bool fromBytes(const QByteArray &bytes, SceneData *target, QString *error = nullptr);
};

} // namespace raf3d::scene
