#include "Scene/SceneObject.h"
#include "Scene/SceneTypes.h"

#include <array>
#include <cmath>
#include <utility>

namespace spatialae::scene {

namespace {

template<typename Enum, size_t N>
bool enumFromName(const std::array<std::pair<Enum, const char *>, N> &table, QStringView name,
                  Enum *out)
{
    for (const auto &[value, text] : table) {
        if (name == QLatin1StringView(text)) {
            *out = value;
            return true;
        }
    }
    return false;
}

template<typename Enum, size_t N>
QString enumName(const std::array<std::pair<Enum, const char *>, N> &table, Enum value)
{
    for (const auto &[v, text] : table) {
        if (v == value)
            return QString::fromLatin1(text);
    }
    return {};
}

constexpr std::array<std::pair<ObjectType, const char *>, 5> kObjectTypes{{
    {ObjectType::Null, "null"},
    {ObjectType::Layer, "layer"},
    {ObjectType::Model, "model"},
    {ObjectType::Camera, "camera"},
    {ObjectType::Light, "light"},
}};

constexpr std::array<std::pair<LightType, const char *>, 5> kLightTypes{{
    {LightType::Parallel, "parallel"},
    {LightType::Spot, "spot"},
    {LightType::Point, "point"},
    {LightType::Ambient, "ambient"},
    {LightType::Environment, "environment"},
}};

constexpr std::array<std::pair<SyncStatus, const char *>, 4> kSyncStatuses{{
    {SyncStatus::Unlinked, "unlinked"},
    {SyncStatus::Linked, "linked"},
    {SyncStatus::Conflict, "conflict"},
    {SyncStatus::MissingInHost, "missingInHost"},
}};

bool finitePositive(double v)
{
    return std::isfinite(v) && v > 0.0;
}

bool inRange(double v, double lo, double hi)
{
    return std::isfinite(v) && v >= lo && v <= hi;
}

} // namespace

QString objectTypeName(ObjectType type)
{
    return enumName(kObjectTypes, type);
}

bool objectTypeFromName(QStringView name, ObjectType *out)
{
    return enumFromName(kObjectTypes, name, out);
}

QString lightTypeName(LightType type)
{
    return enumName(kLightTypes, type);
}

bool lightTypeFromName(QStringView name, LightType *out)
{
    return enumFromName(kLightTypes, name, out);
}

QString syncStatusName(SyncStatus status)
{
    return enumName(kSyncStatuses, status);
}

bool syncStatusFromName(QStringView name, SyncStatus *out)
{
    return enumFromName(kSyncStatuses, name, out);
}

QStringList SceneSettings::validate() const
{
    QStringList errors;
    if (width <= 0 || height <= 0)
        errors << QStringLiteral("composition size must be positive");
    if (!finitePositive(pixelAspect))
        errors << QStringLiteral("pixel aspect must be positive");
    if (!finitePositive(frameRate))
        errors << QStringLiteral("frame rate must be positive");
    if (!finitePositive(duration))
        errors << QStringLiteral("duration must be positive");
    return errors;
}

ObjectData defaultDataFor(ObjectType type)
{
    switch (type) {
    case ObjectType::Null:
        return std::monostate{};
    case ObjectType::Layer:
        return LayerData{};
    case ObjectType::Model:
        return ModelData{};
    case ObjectType::Camera:
        return CameraData{};
    case ObjectType::Light:
        return LightData{};
    }
    return std::monostate{};
}

bool dataMatchesType(const ObjectData &data, ObjectType type)
{
    switch (type) {
    case ObjectType::Null:
        return std::holds_alternative<std::monostate>(data);
    case ObjectType::Layer:
        return std::holds_alternative<LayerData>(data);
    case ObjectType::Model:
        return std::holds_alternative<ModelData>(data);
    case ObjectType::Camera:
        return std::holds_alternative<CameraData>(data);
    case ObjectType::Light:
        return std::holds_alternative<LightData>(data);
    }
    return false;
}

QStringList validateObjectData(const ObjectData &data)
{
    QStringList errors;
    if (const auto *layer = std::get_if<LayerData>(&data)) {
        if (!finitePositive(layer->width) || !finitePositive(layer->height))
            errors << QStringLiteral("layer size must be positive");
        if (!std::isfinite(layer->left) || !std::isfinite(layer->top))
            errors << QStringLiteral("layer content origin is not finite");
    } else if (const auto *model = std::get_if<ModelData>(&data)) {
        if (model->mesh.isEmpty())
            errors << QStringLiteral("model has no mesh reference");
        if (!model->box.isValid())
            errors << QStringLiteral("model box is invalid");
    } else if (const auto *camera = std::get_if<CameraData>(&data)) {
        if (!finitePositive(camera->zoom))
            errors << QStringLiteral("camera zoom must be positive");
        if (!camera->pointOfInterest.isFinite())
            errors << QStringLiteral("camera point of interest is not finite");
        const DepthOfField &dof = camera->depthOfField;
        if (!finitePositive(dof.focusDistance) || !inRange(dof.aperture, 0.0, 1e9) ||
            !inRange(dof.blurLevel, 0.0, 1e9)) {
            errors << QStringLiteral("camera depth of field values out of range");
        }
    } else if (const auto *light = std::get_if<LightData>(&data)) {
        if (!light->color.isFinite() || light->color.x < 0 || light->color.y < 0 ||
            light->color.z < 0) {
            errors << QStringLiteral("light color must be finite and non-negative");
        }
        if (!std::isfinite(light->intensity))
            errors << QStringLiteral("light intensity is not finite");
        if (!inRange(light->coneAngle, 0.0, 180.0))
            errors << QStringLiteral("light cone angle must be 0-180 degrees");
        if (!inRange(light->coneFeather, 0.0, 100.0))
            errors << QStringLiteral("light cone feather must be 0-100 percent");
        if (!light->pointOfInterest.isFinite())
            errors << QStringLiteral("light point of interest is not finite");
    }
    return errors;
}

} // namespace spatialae::scene
