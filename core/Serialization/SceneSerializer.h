#pragma once

#include "Scene/SceneData.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <optional>

namespace spatialae::scene {

// Reads and writes SceneData as JSON (format "spatialae.scene", see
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
    static constexpr int kFormatVersion = 3;

    static QJsonObject toJson(const SceneData &scene);
    static QByteArray toBytes(const SceneData &scene); // indented UTF-8 JSON

    static bool fromJson(const QJsonObject &json, SceneData *target, QString *error = nullptr);
    static bool fromBytes(const QByteArray &bytes, SceneData *target, QString *error = nullptr);

    // One object's animation in the same JSON as scene files (also used for
    // SpatialAe camera rigs). Reading validates every channel; on error
    // nothing is returned and `error` says why.
    static QJsonArray animationToJson(const anim::AnimationContainer &animation);
    static std::optional<anim::AnimationContainer> animationFromJson(const QJsonArray &json,
                                                                     QString *error = nullptr);
};

} // namespace spatialae::scene
